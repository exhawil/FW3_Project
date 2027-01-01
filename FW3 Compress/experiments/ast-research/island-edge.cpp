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
#include <immintrin.h>
using Byte=unsigned char;
#include "island-cluster.inc"
template<bool adjacent>void compare(Byte* p){
    unsigned mask=0;
    for(unsigned i=0;i<32;++i)if(!p[i] || p[i]==p[i+4] || (adjacent && p[i]==p[i+1]))mask|=1u<<i;
    auto expected=std::popcount(mask)>=3?mask:0;
    check(cluster<adjacent>(p)==expected);
}
using Fn=void(*)(unsigned);
int wmain(int argc,wchar_t** argv)try{
    check(argc==2);
    Adapter lib(argv[1]);Context c(lib);
    auto set=[&](const char* name,unsigned mode){auto f=Fn(GetProcAddress(lib.lib,name));check(f);f(mode);};
    set("setDuo",4);set("setDuoKernel",4);
    Region raw(block),wire(capacity),out(block);
    uint32_t state=641293;
    auto random=[&](){state^=state<<13;state^=state>>17;state^=state<<5;return Byte(state);};
    for(unsigned i=0;i<65536;++i){
        auto p=reinterpret_cast<Byte*>(raw.end(36+i%32));
        for(unsigned j=0;j<36;++j)p[j]=random();
        for(unsigned j=0;j<i%6;++j){
            unsigned at=random()%32;
            p[at]=i%3==0?0:p[at+(i%3==1?1:4)];
        }
        compare<false>(p);compare<true>(p);
    }
    puts("mode,frames,private,rejected");
    for(unsigned m:{13,18}){
        set("setCluster",m);
        unsigned frames=0,special=0,rejected=0;
        for(unsigned i=0;i<96;++i){
            auto n=(i<32?8192:i<64?32768:block)-i%32;
            auto p=raw.end(n);
            for(size_t j=0;j<n;++j)p[j]=char(random());
            for(size_t j=32;j+140<n;j+=8192){
                for(unsigned k=0;k<16;++k)p[j+16+k]=p[j+16+k%4];
                p[j]=p[j+1]=p[j+2]=0;
                std::memcpy(p+j+76,p+j,64);
            }
            auto buf=wire.end(n+13);
            auto z=lib.encode(p,n,buf,n+13,&c.opt);
            check(z>=13 && size_t(z)<=n+13);
            auto dst=out.end(n);
            std::memmove(wire.end(z),buf,z);
            buf=wire.end(z);
            c.restore(buf,z,p,dst,n);++frames;
            if(Byte(buf[0])!=151 || Byte(buf[9])!=244)continue;
            ++special;
            for(unsigned k=1;k<=9;++k){
                check(!lib.decode(buf,z-k,dst,n,&c.opt));++rejected;
            }
        }
        check(special>0);
        printf("%u,%u,%u,%u\n",m,frames,special,rejected);
    }
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
