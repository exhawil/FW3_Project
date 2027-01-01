#include "adapter.hpp"
#include <random>
struct Guard {
    char *base,*end;
    Guard(){
        base=(char*)VirtualAlloc(nullptr,capacity+8192,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);
        check(base!=nullptr);end=base+4096+capacity;DWORD old;
        check(VirtualProtect(base,4096,PAGE_NOACCESS,&old)&&VirtualProtect(end,4096,PAGE_NOACCESS,&old));
    }
    ~Guard(){VirtualFree(base,0,MEM_RELEASE);}
};
#ifdef SCOUT_EDGE
#include "scout-edge.inc"
#endif
int wmain(int argc,wchar_t** argv)try{
    check(argc==3 || argc==4);
    Adapter a(argv[1]),b(argv[2]),c(argv[argc-1]);
    for(auto lib:{a.lib,b.lib,c.lib})for(auto name:{"setDuo","setDuoKernel"}){
        auto f=(void(*)(unsigned))GetProcAddress(lib,name);check(f);f(4);
    }
    Context x(a),y(b),z(c);
#ifdef LITERAL_TRIAL
    for(auto lib:{a.lib,b.lib,c.lib}){
        auto select=(void(*)(unsigned))GetProcAddress(lib,"setLiteral");check(select);select(LITERAL_TRIAL);
    }
#endif
#ifdef SCOUT_EDGE
    check(argc==4);
    return scoutEdges(x,y,z);
#endif
    Guard input,control,trial,decoded;
    std::mt19937 rng(1664);
    puts("shape,bytes,capacity,written,tag");
    for(unsigned shape=0;shape<6;++shape){
        char* data=input.end-block;
        for(unsigned j=0;j<block;++j){
            auto v=rng();
            data[j]=char(shape==0?0:shape==1?v:shape==2?v%5:shape==3?32+(v%64):
                         shape==4?(j%131072<2100?v:j%11):j%37);
        }
        for(size_t n:{2047u,2048u,2049u,4096u,8192u,65535u,65536u,65537u,131071u,131072u,
                      131073u,262143u,262144u,262145u,1048576u,4194303u,4194304u}){
            auto src=input.end-n;
            for(auto cap:{n-32,n,n+32,n+48,n+64,n+96,capacity}){
                auto gold=control.end-cap,buf=trial.end-cap;
                auto used=x.a.encode(src,n,gold,cap,&x.opt);
                check(used>=0 && size_t(used)<=cap);
                for(auto ctx:{&y,&z}){
                    if(argc==3 && ctx==&z)break;
                    std::fill_n(buf,cap,char(0xcd));
                    auto got=ctx->a.encode(src,n,buf,cap,&ctx->opt);
                    if(got!=used || (got>0 && memcmp(gold,buf,got))){
                        fprintf(stderr,"shape=%u n=%zu cap=%zu arm=%d expected=%lld got=%lld\n",
                                shape,n,cap,ctx==&y?1:2,used,got);
                        check(false);
                    }
                    if(got>0){
                        std::memmove(trial.end-got,buf,got);
                        x.restore(trial.end-got,got,src,decoded.end-n,n);
                        ctx->restore(gold,used,src,decoded.end-n,n);
                    }
                }
                if(cap==capacity)check(used>0);
                size_t h=9+((used && uint8_t(gold[0])==243)?(n+131071)/131072:0);
                printf("%u,%zu,%zu,%lld,%u\n",shape,n,cap,used,used>int64_t(h)?uint8_t(gold[h]):0);
            }
        }
    }
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
