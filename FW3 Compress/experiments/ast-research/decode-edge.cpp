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
static void fill(char* dest,size_t n,unsigned style,unsigned seed,const Bytes& real){
    if(style==0){std::memcpy(dest,real.data(),n);return;}
    static constexpr size_t offsets[]={1,2,3,4,7,8,15,16,17,31,32,257,4095,32768,65535,131073};
    size_t pos=0;
    auto next=[&](){seed=seed*1664525+1013904223;return seed>>8;};
    if(style==5 || style==6){
        while(pos<n){
            auto run=style==5?2048+next()%8192:257+next()%1024;
            while(pos<n && run--)dest[pos++]=char(next());
            if(pos<32768)continue;
            auto length=style==5?513+next()%1024:13+next()%128;
            size_t distance=512+next()%32000;
            while(pos<n && length--){dest[pos]=dest[pos-distance];++pos;}
        }
        return;
    }
    while(pos<n){
        size_t count=1+next()%31;
        if(style==2)count=1+next()%7;
        if(style==3)count=1+next()%1024;
        while(pos<n && count--){
            auto v=next();
            dest[pos++]=style==4?char(32+v%90):char(v&63);
        }
        auto offset=offsets[next()%std::size(offsets)];
        if(pos<offset)continue;
        count=(style==2?4+next()%5:style==3?65536+next()%2:3+next()%80);
        while(pos<n && count--){dest[pos]=dest[pos-offset];++pos;}
    }
}
int wmain(int argc,wchar_t** argv)try{
    check(argc==5 || argc==6);
    unsigned candidate=argc==6?unsigned(std::stoul(argv[5])):0;
    Adapter a(argv[2]),b(argv[3]),c(argv[4]);
    if(candidate>=763){
        auto selectMode=reinterpret_cast<void(*)(unsigned)>(GetProcAddress(c.lib,"setWalk"));
        if(selectMode)selectMode(candidate);
    }
    Context early(a),base(b),lab(c);
    Region input(block),pack(capacity),output(block);
    Bytes tmp(capacity),real(block);
    std::ifstream file(fs::path(argv[1])/"02-medium"/"0000.bin",std::ios::binary);
    do{check(bool(file.read(real.data(),block)));
        base.pack(real.data(),block,tmp.data());
    }while((unsigned char)tmp[0]!=243);
    Bytes sparse(block);
    const bool sparseCandidate=(candidate>=738 && candidate<=761) || candidate==1417
#ifdef RIDGE_EDGE
        || candidate==RIDGE_EDGE
#endif
        ;
    if(sparseCandidate){
        std::ifstream hard(fs::path(argv[1])/"03-hard"/"0000.bin",std::ios::binary);
        do{
            check(bool(hard.read(sparse.data(),block)));
            auto old=base.pack(sparse.data(),block,tmp.data());
            if(lab.pack(sparse.data(),block,tmp.data())!=old)break;
        }while(true);
    }
    puts("raw,pattern,codec,tag,packed");
    for(size_t center:{4096u,32768u,65536u,131072u,262144u,1048576u,4194304u})
    for(int delta:{-17,-8,-1,0,1,8,17})for(unsigned pattern=0;pattern<(sparseCandidate?9:candidate?7:5);++pattern){
        size_t n=center+delta;if(n>block)continue;
        auto src=input.end(n);
        if(pattern==7)std::memcpy(src,sparse.data(),n);
        else if(pattern==8){
            for(size_t at=0;at<n;at+=131072){
                const auto& from=(at/131072)%3==2?real:sparse;
                std::memcpy(src+at,from.data()+at,std::min<size_t>(131072,n-at));
            }
        }else fill(src,n,pattern,unsigned(n*7+pattern),real);
        for(unsigned m=0;m<2;++m){
            auto& ctx=candidate?(m?lab:base):(m?base:early);
            auto bytes=ctx.pack(src,n,tmp.data());
            auto packed=pack.end(bytes);
            std::memcpy(packed,tmp.data(),bytes);
            auto dst=output.end(n);
            lab.restore(packed,bytes,src,dst,n);
            if(candidate){
                base.restore(packed,bytes,src,dst,n);
                early.restore(packed,bytes,src,dst,n);
                if(m){
                    auto sz=lab.pack(src,n,tmp.data());
                    check(sz==bytes && !std::memcmp(tmp.data(),packed,bytes));
                }
            }else if(m){
                auto sz=lab.pack(src,n,tmp.data());
                check(sz==bytes && !std::memcmp(tmp.data(),packed,bytes));
                early.restore(tmp.data(),bytes,src,dst,n);
            }
            packed[1]^=1;
            check(!c.decode(packed,bytes,dst,n,&lab.opt));
            packed[1]^=1;
            check(!c.decode(packed,bytes,output.end(n-1),n-1,&lab.opt));
            std::memmove(packed+1,packed,bytes-1);
            check(!c.decode(packed+1,bytes-1,dst,n,&lab.opt));
            printf("%zu,%u,%u,%u,%zu\n",n,pattern,candidate?(m?candidate:659u):(m?654u:573u),unsigned((unsigned char)tmp[0]),bytes);
        }
    }
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
