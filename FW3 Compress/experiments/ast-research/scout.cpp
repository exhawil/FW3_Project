#include "sequence-driver.hpp"
#include <chrono>
using Clock=std::chrono::steady_clock;
using U=unsigned;
using Fn=void(*)(unsigned);
int wmain(int argc,wchar_t** argv)try{
    check(argc==4 && SetProcessAffinityMask(GetCurrentProcess(),1));
    Adapter a(argv[2]),b(argv[3]);
    for(auto lib:{a.lib,b.lib})for(auto name:{"setDuo","setDuoKernel"}){
        auto f=Fn(GetProcAddress(lib,name));check(f);f(4);
    }
    auto take=(void(*)(uint64_t*))GetProcAddress(b.lib,"takeScout");
    check(take);
    Context ref(a),trial(b);
    Bytes original(capacity),packet(capacity+4096),out(block);
    puts("set,frame,pass,mode,raw,packed,ns,cycles,slot,command,tables,stream,compact,literal,visited,sections,commands,residual,tinySetup,tinyStream,tinyParts,tinyCmd,tinyTicks,allTicks,probes,first,reps,early,longgap,hits,same,before,after,firsthit,short,far,bytes,gaps,chain,chained");
    visitFrames(argv[1],[&](const char* name,U i,char* p,size_t n){
        if(name[1]>'2')return;
        auto x=ref.pack(p,n,original.data());ref.restore(original.data(),x,p,out.data(),n);
        for(U t=0;t<4;++t){
            unsigned mode=0;
            auto dest=packet.data()+64*((i+t)%64);
            std::memset(dest,0xcd,capacity);
            ULONG64 u,v;
            check(QueryThreadCycleTime(GetCurrentThread(),&u));
            auto start=Clock::now();
            auto y=trial.pack(p,n,dest);
            auto end=Clock::now();
            check(QueryThreadCycleTime(GetCurrentThread(),&v));
            uint64_t fields[32];take(fields);
            check(x==y && !memcmp(original.data(),dest,y));
            trial.restore(dest,y,p,out.data(),n);
            auto ns=std::chrono::duration_cast<std::chrono::nanoseconds>(end-start).count();
            printf("%c,%u,%u,%u,%zu,%zu,%lld,%llu",name[1],i,t,mode,n,y,ns,v-u);
            for(int k=0;k<32;++k)printf(",%llu",fields[k]);
            puts("");
        }
    });
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
