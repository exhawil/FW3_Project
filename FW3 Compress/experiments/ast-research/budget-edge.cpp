#include "adapter.hpp"
#include <array>
#include <bit>
struct Region {
    char* p;
    size_t bytes;
    explicit Region(size_t size):bytes(size){
        check(size%4096==0);
        p=(char*)VirtualAlloc(nullptr,bytes+8192,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);
        check(p!=nullptr);
        DWORD old;
        check(VirtualProtect(p,4096,PAGE_NOACCESS,&old));
        check(VirtualProtect(p+bytes+4096,4096,PAGE_NOACCESS,&old));
    }
    ~Region(){VirtualFree(p,0,MEM_RELEASE);}
    char* end(size_t len){check(len<=bytes);return p+4096+bytes-len;}
};
#include <span>
#include <immintrin.h>
using Byte=unsigned char;
using Input=std::span<const Byte>;
using Output=std::span<Byte>;
constexpr size_t limit=block;
static void expect(bool value){if(!value)throw 1;}
#include "islands.hpp"
template<unsigned id>void fields(Region& memory){
    using namespace islands::mini;
    const size_t values[]={0,1,31,32,63,64,127,128,255,256,511,512,2047,2048,
        8191,8192,16383,16384,65535,65536,262143,262144,524287,524288,block-13};
    unsigned good=0,bad=0;
    for(auto g:values)for(auto m:values)for(auto d:values)for(auto prev:{size_t(0),d+1}){
        Byte tmp[9];
        auto len=write<id>(tmp,g,m+12,d+1,prev);
        auto addr=(Byte*)memory.end(len);
        auto used=write<id>(addr,g,m+12,d+1,prev);
        check(used==len && !std::memcmp(addr,tmp,len));
        Input s(addr,len);auto r=read<id>(s,prev);
        check(s.empty() && r.gap==g && r.length==12+m && r.distance==d+1);++good;
        if(g==m || m==d)for(unsigned cut=0;cut<len;++cut){
            auto head=(Byte*)memory.end(cut);
            if(cut)std::memcpy(head,tmp,cut);
            Input shortInput(head,cut);
            try{read<id>(shortInput,prev);check(false);}catch(int){++bad;}
        }
    }
    printf("fields,%u,%u,%u\n",id,good,bad);
}
int wmain(int argc,wchar_t** argv)try{
    check(argc==4);Adapter a(argv[2]),b(argv[3]);Context old(a),lab(b);
    auto set=reinterpret_cast<void(*)(unsigned)>(GetProcAddress(b.lib,"setMini"));check(set!=nullptr);
    Region in(block),encoded(capacity),decoded(block);
    puts("set,mode,good,bad");
    fields<1>(encoded);fields<2>(encoded);fields<3>(encoded);
    fields<4>(encoded);fields<5>(encoded);fields<6>(encoded);
    Bytes buf(capacity);
    for(unsigned mode=1;mode<=12;++mode){
        unsigned pass=0,fail=0;
        for(unsigned n:{4096,4097,65537,262141,1048583,4194303,4194304}){
            auto src=in.end(n);
            for(unsigned style:{0,1,2}){
                unsigned seed=11951+n;
                for(unsigned i=0;i<n;++i){
                    seed^=seed<<13;seed^=seed>>17;seed^=seed<<5;
                    src[i]=char(seed>>8);
                }
                for(size_t i=113;i+80<n;i+=style==1?4093:3079){
                    if(style==0)std::memset(src+i,0,25);
                    else{
                        auto d=style==1?std::min<size_t>(i,131073):83;
                        src[i-d]=0;
                        std::memcpy(src+i,src+i-d,64);
                    }
                }
                set(mode);auto bytes=lab.pack(src,n,buf.data());set(0);
                auto p=encoded.end(bytes);
                std::memcpy(p,buf.data(),bytes);
                if(Byte(p[0])!=151 || Byte(p[9])!=240+mode)
                    std::fprintf(stderr,"mode %u n %u style %u got %u / %u\n",mode,n,style,Byte(p[0]),Byte(p[9]));
                check(Byte(p[0])==151 && Byte(p[9])==240+mode);
                lab.restore(p,bytes,src,decoded.end(n),n);++pass;
                auto reject=[&](size_t len,size_t cap){
                    check(!b.decode(encoded.end(len),len,decoded.end(cap),cap,&lab.opt));++fail;
                };
                check(!a.decode(p,bytes,decoded.end(n),n,&old.opt));++fail;
                reject(bytes,n-1);
                for(unsigned k:{1,9,10,11,12}){
                    p[k]^=char(k==9?128:1);reject(bytes,n);p[k]^=char(k==9?128:1);
                }
                if(mode==4){p[13]=0;p[14]=0;reject(bytes,n);}
                if(mode>=7){std::memset(p+bytes-3,255,3);reject(bytes,n);}
                for(size_t cut:{size_t(12),size_t(13),size_t(14),bytes/2,bytes-1}){
                    std::memcpy(encoded.end(cut),buf.data(),cut);reject(cut,n);
                }
            }
        }
        printf("frames,%u,%u,%u\n",mode,pass,fail);
        std::fflush(stdout);
    }
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
