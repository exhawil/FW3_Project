#include "sequence-driver.hpp"
#ifdef SCOUT_EFF
#include "core-queue.hpp"
#endif
#include <chrono>
using Clock=std::chrono::steady_clock;
int wmain(int argc,wchar_t** argv)try{
#if defined(MISS_HOLD)
    check(argc>5 && SetProcessAffinityMask(GetCurrentProcess(),1));
    Adapter audit(argv[1]);
    for(auto name:{"setDuo","setDuoKernel"}){
        auto f=(void(*)(unsigned))GetProcAddress(audit.lib,name);check(f);f(4);
    }
    auto take=(void(*)(uint64_t*))GetProcAddress(audit.lib,"missTake");
    check(take);
    Context tracer(audit);
#elif defined(SCOUT_EFF)
    Cores topology;
    check(argc==5 && !topology.e.empty() && !topology.p.empty());
    const unsigned selected=topology.e.front();
    check(topology.efficiency[selected]<topology.efficiency[topology.p.front()]);
    check(SetProcessAffinityMask(GetCurrentProcess(),DWORD_PTR(1)<<selected));
    fprintf(stderr,"logical CPU %u, efficiency %u\n",selected,topology.efficiency[selected]);
#else
    check(argc==5 && SetProcessAffinityMask(GetCurrentProcess(),1));
#endif
    Adapter a(argv[2]),b(argv[3]),c(argv[4]);
    for(auto lib:{a.lib,b.lib,c.lib})for(auto name:{"setDuo","setDuoKernel"}){
        auto f=(void(*)(unsigned))GetProcAddress(lib,name);check(f);f(4);
    }
    Context x(a),y(b),z(c);Context* arms[]={&x,&y,&z};
    constexpr int order[6][3]={{0,1,2},{1,2,0},{2,0,1},{2,1,0},{1,0,2},{0,2,1}};
    Bytes ref(capacity),packet(capacity+4096),out(block+4096);
#ifdef TIER_BATCH
    Bytes revised(capacity);
#endif
    puts("set,frame,raw,packed,pass,pos,mode,enc,dec,ec,dc");
#ifdef MISS_HOLD
    Bytes file(block);
    for(int jfile=5;jfile<argc;++jfile){
        std::ifstream f(argv[jfile],std::ios::binary|std::ios::ate);
        check(bool(f));
        auto n=size_t(f.tellg());f.seekg(0);
        char* raw=file.data();
        check(n && n<=block && f.read(raw,n));
        unsigned i=jfile-5;
        uint64_t stats[36*16]{};
        take(stats);
        auto z0=tracer.pack(raw,n,packet.data());
        take(stats);
        tracer.restore(packet.data(),z0,raw,out.data(),n);
        int which=3;
        for(int j=0;j<36;++j)if(stats[j*16]){
            check(which==3 || which==j/12);
            which=j/12;
        }
        char group[2]={'0',char('0'+which)};
        auto size=x.pack(raw,n,ref.data());
        check(size==z0 && !memcmp(ref.data(),packet.data(),size));
#else
    visitFrames(argv[1],[&](const char* group,unsigned i,char* raw,size_t n){
        if(group[1]>'2')return;
        auto size=x.pack(raw,n,ref.data());
#endif
#ifdef TIER_BATCH
        auto expected=y.pack(raw,n,revised.data());
        x.restore(ref.data(),size,raw,out.data(),n);
        y.restore(revised.data(),expected,raw,out.data(),n);
#ifdef PIN_FIXED
        z.restore(revised.data(),expected,raw,out.data(),n);
        y.restore(ref.data(),size,raw,out.data(),n);
#endif
#endif
        for(int t=-1;t<6;++t)for(int j=0;j<3;++j){
            int arm=order[(i+t+1)%6][j];
            auto& ctx=*arms[arm];
#ifdef SCOUT_EFF
            check(GetCurrentProcessorNumber()==selected);
#endif
            auto buf=packet.data()+((i+t+1)%64)*64;
            auto dst=out.data()+((i+t+1)%64)*64;
            std::memset(buf,0xcd,capacity);
            std::memset(dst,0x59,n);
            ULONG64 p,q,r,s;check(QueryThreadCycleTime(GetCurrentThread(),&p));
            auto u=Clock::now();
            auto used=ctx.pack(raw,n,buf);
            auto v=Clock::now();
            check(QueryThreadCycleTime(GetCurrentThread(),&q));
#ifdef TIER_BATCH
#ifdef PIN_FIXED
            bool changedArm=arm==1;
#else
            bool changedArm=arm!=0;
#endif
            check(used==(changedArm?expected:size) && !memcmp(changedArm?revised.data():ref.data(),buf,used));
#else
            check(used==size && !memcmp(ref.data(),buf,size));
#endif
            check(QueryThreadCycleTime(GetCurrentThread(),&r));
            auto w=Clock::now();
            auto got=ctx.a.decode(buf,used,dst,n,&ctx.opt);
            auto end=Clock::now();
#ifdef SCOUT_EFF
            check(GetCurrentProcessorNumber()==selected);
#endif
            check(QueryThreadCycleTime(GetCurrentThread(),&s));
            check(got==n && !memcmp(dst,raw,n) && q>p && s>r);
            auto enc=std::chrono::duration_cast<std::chrono::nanoseconds>(v-u).count();
            auto dec=std::chrono::duration_cast<std::chrono::nanoseconds>(end-w).count();
            printf("%c,%u,%zu,%zu,%d,%d,%d,%lld,%lld,%llu,%llu\n",group[1],i,n,used,t,j,arm,enc,dec,q-p,s-r);
        }
#ifdef MISS_HOLD
    }
#else
    });
#endif
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
