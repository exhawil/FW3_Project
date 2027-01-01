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
    auto set=Fn(GetProcAddress(b.lib,"setRoute"));
    auto take=(void(*)(uint64_t*))GetProcAddress(b.lib,"takeRoute");
    check(set && take);
    Context ref(a),trial(b);
    Bytes original(capacity),packet(capacity+4096),out(block);
    puts("set,frame,pass,mode,raw,packed,ns,cycles,slot,command,tables,stream,compact,literal,visited,sections,commands,residual"
#ifdef MISS_PHASE
         ",changed,decode"
#endif
    );
    visitFrames(argv[1],[&](const char* name,U i,char* p,size_t n){
        if(name[1]>'2')return;
#ifdef MISS_PHASE
        // No phase variant is instantiated on the text policy.
        if(name[1]=='1')return;
        Bytes expected[8];
#endif
        auto x=ref.pack(p,n,original.data());ref.restore(original.data(),x,p,out.data(),n);
        for(U t=0;t<3;++t)for(U j=0;j<8;++j){
            unsigned mode=(i+3*t+(t==1?7-j:j))%8;
            set(mode);
            auto dest=packet.data()+64*((i+t)%64);
            std::memset(dest,0xcd,capacity);
            ULONG64 u,v;
            check(QueryThreadCycleTime(GetCurrentThread(),&u));
            auto start=Clock::now();
            auto y=trial.pack(p,n,dest);
            auto end=Clock::now();
            check(QueryThreadCycleTime(GetCurrentThread(),&v));
            uint64_t fields[12];take(fields);
#ifdef MISS_PHASE
            bool changed=x!=y || memcmp(original.data(),dest,y)!=0;
            if(mode==0)check(!changed);
            if(!t)expected[mode].assign(dest,dest+y);
            else check(expected[mode].size()==y && !memcmp(expected[mode].data(),dest,y));
            std::memset(out.data(),0x45,n);
            auto a0=Clock::now();
            auto raw=trial.a.decode(dest,y,out.data(),n,&trial.opt);
            auto a1=Clock::now();
            check(raw==n && !memcmp(p,out.data(),n));
            if(!t)ref.restore(dest,y,p,out.data(),n);
#else
            check(x==y && !memcmp(original.data(),dest,y));
            trial.restore(dest,y,p,out.data(),n);
#endif
            auto ns=std::chrono::duration_cast<std::chrono::nanoseconds>(end-start).count();
            printf("%c,%u,%u,%u,%zu,%zu,%lld,%llu",name[1],i,t,mode,n,y,ns,v-u);
            for(int k=0;k<10;++k)printf(",%llu",fields[k]);
#ifdef MISS_PHASE
            printf(",%u,%lld",unsigned(changed),std::chrono::duration_cast<std::chrono::nanoseconds>(a1-a0).count());
#endif
            puts("");
        }
    });
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
