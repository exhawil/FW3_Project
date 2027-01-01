#include "sequence-driver.hpp"
#include <chrono>
using Clock=std::chrono::steady_clock;
int wmain(int argc,wchar_t** argv)try{
    check(argc==5 && SetProcessAffinityMask(GetCurrentProcess(),1));
    Adapter a(argv[2]),b(argv[3]),c(argv[4]);
    for(auto lib:{a.lib,b.lib,c.lib})for(auto name:{"setDuo","setDuoKernel"}){
        auto f=(void(*)(unsigned))GetProcAddress(lib,name);check(f);f(4);
    }
    Context x(a),y(b),z(c); Context* readers[]={&x,&y,&z};
    constexpr int order[6][3]={{0,1,2},{1,2,0},{2,0,1},{2,1,0},{1,0,2},{0,2,1}};
    Bytes packet(capacity),out(block+4096);
    puts("set,frame,raw,packed,pass,pos,reader,ns,cycles");
    visitFrames(argv[1],[&](const char* group,unsigned i,char* raw,size_t n){
        auto size=x.pack(raw,n,packet.data());
        for(int t=-1;t<6;++t)for(int j=0;j<3;++j){
            if(group[1]>'2' && t>=0)continue;
            int arm=order[(i+t+1)%6][j];
            auto& ctx=*readers[arm];
            char* dest=out.data()+((i+t+1)%64)*64;
            std::memset(dest,0x59,n);
            ULONG64 u,v;check(QueryThreadCycleTime(GetCurrentThread(),&u));
            auto start=Clock::now();
            auto got=ctx.a.decode(packet.data(),size,dest,n,&ctx.opt);
            auto stop=Clock::now();
            check(QueryThreadCycleTime(GetCurrentThread(),&v));
            check(got==n && !memcmp(dest,raw,n) && v>u);
            auto elapsed=std::chrono::duration_cast<std::chrono::nanoseconds>(stop-start).count();
            printf("%c,%u,%zu,%zu,%d,%d,%d,%lld,%llu\n",group[1],i,n,size,t,j,arm,elapsed,v-u);
        }
    });
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
