// Independent files. All measured arms share a module, reader and context.
#include "sequence-driver.hpp"
#include <chrono>
using Clock=std::chrono::steady_clock;
using Fn=void(*)(unsigned);
int wmain(int argc,wchar_t** argv)try{
    check(argc>2 && SetProcessAffinityMask(GetCurrentProcess(),1));
    Adapter lib(argv[1]);
    for(auto name:{"setDuo","setDuoKernel"}){
        auto f=Fn(GetProcAddress(lib.lib,name));check(f);f(4);
    }
#ifdef CLUSTER_TEST
    auto select=Fn(GetProcAddress(lib.lib,"setCluster"));check(select);
#else
    auto select=Fn(GetProcAddress(lib.lib,"setLiteral"));check(select);
#endif
    Context ctx(lib);
    Bytes raw(block),packet(capacity+4096),out(block+4096);
#ifdef CLUSTER_TEST
    constexpr unsigned ids[]={0,1,13,18};
#elif defined(PLAN_TEST)
    constexpr unsigned ids[]={11,5,6,7};
#else
    constexpr unsigned ids[]={0,1,4,5};
#endif
    constexpr unsigned order[4][4]={{0,1,3,2},{1,2,0,3},{2,3,1,0},{3,0,2,1}};
    puts("file,raw,trial,mode,packed,changed,enc,dec,ec,dc");
    for(int i=0;i<argc-2;++i){
        std::ifstream f(argv[i+2],std::ios::binary|std::ios::ate);
        check(bool(f));size_t n=f.tellg();f.seekg(0);
        check(n && n<=block && f.read(raw.data(),n));
        Bytes reference[4];
        for(unsigned m=0;m<4;++m){
            select(ids[m]);
            auto z=ctx.pack(raw.data(),n,packet.data());
            reference[m].assign(packet.begin(),packet.begin()+z);
#ifdef PLAN_TEST
            if(m==1)check(reference[0]==reference[1]);
#endif
            ctx.restore(packet.data(),z,raw.data(),out.data(),n);
        }
        for(int t=-1;t<8;++t)for(unsigned m:order[(i+(t<0?0:t<4?t:7-t))%4]){
            auto shift=64*((i+t+1)%64);
            auto p=packet.data()+shift,dst=out.data()+shift;
            memset(p,0x45,capacity);memset(dst,0xcd,n);
            select(ids[m]);
            ULONG64 a,b,c,d;
            check(QueryThreadCycleTime(GetCurrentThread(),&a));
            auto start=Clock::now();
            auto z=ctx.pack(raw.data(),n,p);
            auto packed=Clock::now();
            check(QueryThreadCycleTime(GetCurrentThread(),&b));
            check(z==reference[m].size() && !memcmp(p,reference[m].data(),z));
            check(QueryThreadCycleTime(GetCurrentThread(),&c));
            auto decode=Clock::now();
            auto got=lib.decode(p,z,dst,n,&ctx.opt);
            auto done=Clock::now();
            check(QueryThreadCycleTime(GetCurrentThread(),&d));
            check(got==n && !memcmp(dst,raw.data(),n));
            auto ns=[](auto x){return std::chrono::duration_cast<std::chrono::nanoseconds>(x).count();};
            printf("%d,%zu,%d,%u,%zu,%d,%lld,%lld,%llu,%llu\n",i,n,t,ids[m],z,int(reference[m]!=reference[0]),
                   ns(packed-start),ns(done-decode),b-a,d-c);
        }
    }
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
