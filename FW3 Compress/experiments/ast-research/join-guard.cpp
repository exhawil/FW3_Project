#include "cmd-parts.hpp"
#include "wide-policy.hpp"
#include <random>
using namespace streamlab;
struct Span {
    char *base,*first,*end;
    explicit Span(size_t n){
        n=(n+4095)&~size_t(4095);
        base=(char*)VirtualAlloc(nullptr,n+8192,MEM_RESERVE,PAGE_NOACCESS);
        check(base!=nullptr);first=base+4096;end=first+n;
        check(VirtualAlloc(first,n,MEM_COMMIT,PAGE_READWRITE)==first);
    }
    ~Span(){VirtualFree(base,0,MEM_RELEASE);}
};
int wmain(int argc,wchar_t** argv)try{
    check(argc==4);
    Adapter a(argv[1]),b(argv[2]),c(argv[3]);
    for(auto v:{&a,&b,&c})for(auto name:{"setDuo","setDuoKernel"}){
        auto f=Fn(GetProcAddress(v->lib,name));check(f);f(4);
    }
    Context slot(a),orbit(b),hybrid(c);
    Span input(block),output(block),compressed(capacity);
    Bytes ref(capacity);
    std::mt19937 rng(1608);
    puts("shape,count,selected,saved,corruption,truncated");
    for(U pattern=0;pattern<6;++pattern){
        U count=0,selected=0,damaged=0,truncated=0;
        long long saved=0;
        for(U j=0;j<44;++j){
            constexpr U sizes[]={4095,4096,4097,8191,8192,32768,65535,65536,65537,131071,131072,131073,
                                262143,262144,262145,524288,1048575,1048576,2097152,4194302,4194303,4194304};
            U n=j<std::size(sizes)?sizes[j]:4096+rng()%180000;
            auto p=input.end-n;
            for(U k=0;k<n;++k){
                U r=rng(),d=1+(r>>12)%4096;
                switch(pattern){
                    case 0:p[k]=char(32+r%93);break;
                    case 1:p[k]=char('A'+r%7);break;
                    case 2:p[k]=char('A'+((k/7)%13));break;
                    case 3:p[k]=k>=d && (r%8)?p[k-d]:char('a'+r%26);break;
                    case 4:p[k]=char((r%4)?'A'+r%18:0);break;
                    default:p[k]=char(k%131072==0?'X':('a'+(k%13==0)));break;
                }
            }
            auto want=slot.pack(p,n,ref.data());
            bool text=selectProfile({(B*)p,n})==77 && wide::allowed((B*)p,n);
            auto bytes=text?orbit.pack(p,n,ref.data()):want;
            auto sz=hybrid.pack(p,n,compressed.first);
            check(bytes==sz && !memcmp(compressed.first,ref.data(),sz));
            auto start=compressed.end-sz;
            std::memmove(start,compressed.first,sz);
            hybrid.restore(start,sz,p,output.end-n,n);
            slot.restore(start,sz,p,output.end-n,n);
            ++count;selected+=text;saved+=static_cast<long long>(want)-static_cast<long long>(sz);
            start[1]^=8;
            check(!c.decode(start,sz,output.end-n,n,&hybrid.opt));++damaged;
            start[1]^=8;
            check(!c.decode(start,sz-1,output.end-n,n,&hybrid.opt));++truncated;
        }
        printf("%u,%u,%u,%lld,%u,%u\n",pattern,count,selected,saved,damaged,truncated);
    }
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
