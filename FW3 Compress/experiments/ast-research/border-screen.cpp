#include "sequence-driver.hpp"
#include <chrono>
using Clock=std::chrono::steady_clock;
using Us=std::chrono::duration<double,std::micro>;
using Select=void(*)(unsigned);
int wmain(int argc,wchar_t** argv)try{
    check(argc==5 && SetProcessAffinityMask(GetCurrentProcess(),1));
    Adapter a(argv[2]),b(argv[3]),c(argv[4]);
    Context base(a),direct(b),previous(c);
    auto select=Select(GetProcAddress(b.lib,"setBorder"));
    auto original=Select(GetProcAddress(c.lib,"setBorder"));
    check(select && original);
    original(2);
    Bytes gold(capacity),packed(capacity),out(block);
    puts("set,frame,raw,trial,mode,packed,enc,dec");
    visitFrames(argv[1],[&](const char* name,unsigned frame,char* p,size_t n){
        if(name[1]!='2' || frame%4!=0)return;
        auto ref=previous.pack(p,n,gold.data());
        int trials=6;
        constexpr int ids[]={-2,-1,1,4,5,6};
        for(int t=-1;t<trials;++t)for(unsigned j=0;j<6;++j){
            int mode=ids[(j+t+1+frame)%6];
            select(mode<0?0:mode);
            auto& ctx=mode==-2?base:mode==-1?previous:direct;
            auto t0=Clock::now();
            auto bytes=ctx.pack(p,n,packed.data());
            auto t1=Clock::now();
            std::fill_n(out.data(),n,char(0xcd));
            auto d0=Clock::now();
            auto got=ctx.a.decode(packed.data(),bytes,out.data(),n,&ctx.opt);
            auto d1=Clock::now();
            check(got==n && !std::memcmp(out.data(),p,n));
            if(mode!=-2)check(bytes==ref && !std::memcmp(gold.data(),packed.data(),bytes));
            printf("%s,%u,%zu,%d,%d,%zu,%.3f,%.3f\n",name,frame,n,t,mode,bytes,
                Us(t1-t0).count(),Us(d1-d0).count());
        }
    });
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
