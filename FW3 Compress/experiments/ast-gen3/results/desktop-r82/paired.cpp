// Benchmark immutable preplanned jobs, rematerializing writable copies outside timing.
// Build instructions in results/desktop-r82.
#define wmain original_main
#include "bench.cpp"
#undef wmain
#include "stream.hpp"
#define ROUTE_FILE 6
#define SPARSE_TRIAL
#include "route-pair.hpp"
using Totals=std::array<uint64_t,3*2*4*8>;
using Take=void(*)(uint64_t*);
static uint64_t cycles(){
    ULONG64 t=0;
    need(QueryThreadCycleTime(GetCurrentThread(),&t));return t;
}
int wmain(int argc,wchar_t** argv)try{
    need(argc==7);
    unsigned workers=std::stoul(argv[5]),rounds=std::stoul(argv[6]);
    need(workers && workers<=32 && rounds<=12);
    if(workers==1)need(SetThreadAffinityMask(GetCurrentThread(),1)!=0);
    Api decoder(argv[1]);
    auto file0=fs::absolute(argv[2]),file1=fs::absolute(argv[3]);
    RouteApi a(file0.c_str(),true),b(file1.c_str(),true);
    a.parallel=b.parallel=workers!=1;a.arm=b.arm=6;
    auto take=(Take)GetProcAddress(b.active.mod,"getAttempts");
    need(!take || workers==1);
    auto source=input(argv[4]);
    const auto digest=hash(source);
    struct Group{Batch batch;size_t pos,n;std::vector<Bytes> saved;};
    std::vector<Group> groups;
    Counts stats;
    Bytes work(groupBytes),restored(groupBytes);
    Packets pk;
    Scout scout;
    for(size_t i=0;i<source.size();i+=groupBytes){
        auto n=std::min(groupBytes,source.size()-i);
        auto& g=groups.emplace_back();
        g.pos=i;g.n=n;g.batch.plan(Out(source).subspan(i,n),stats);
        auto rem=std::span(g.batch.jobs);
        while(!rem.empty()){
            auto s=rem.first(std::min(cohort,rem.size()));
            if(scanGroup(s,Full4))scout.scan<509,true,true,true,true,16,4096>(s,[](U){});
            rem=rem.subspan(s.size());
        }
        size_t j=0;
        for(auto& job:g.batch.jobs){
            size_t off=job.raw.data()-source.data()-i;
            job.disposable=Out(work).subspan(off,job.raw.size());
            job.raw=job.disposable;
            job.restored=Out(restored).subspan(off,job.raw.size());
            job.packet=pk.packet(j++).first(room+header);
            job.releaseAt=0;
        }
#ifdef PER_ARM
        g.saved.resize(2*j);
#else
        g.saved.resize(j);
#endif
    }
    Pool<RouteBase> p0(workers,a),p1(workers,b);
    Pool<DuoBase> dp(workers,decoder);
    puts("trial,arm,workers,bytes,pack_ms,unpack_ms,cycles,source,wire");
    Totals total{};
    for(int run=-1;run<int(rounds);++run)for(int slot=0;slot<2;++slot){
        int arm=slot^(std::max(run,0)&1);
        auto& pool=arm?p1:p0;
        double elapsed=0,dec=0;uint64_t ticks=0,wire=0;
        size_t size=24;
        for(auto& g:groups){
            auto& jobs=g.batch.jobs;
            std::memcpy(work.data(),source.data()+g.pos,g.n);
            auto tc=cycles();
            auto start=Clock::now();
            pool.run(jobs,Prepared,true);
            elapsed+=ms(Clock::now()-start);
            ticks+=cycles()-tc;
            if(arm && take){
                Totals values{};take(values.data());
                for(size_t k=0;k<values.size();++k)total[k]+=values[k];
            }
            size+=12+4*g.batch.count;
            for(size_t k=0;k<jobs.size();++k){
                auto x=jobs[k].wire();
#ifdef PER_ARM
                auto& saved=g.saved[arm*jobs.size()+k];
                if(run<0)saved.assign(x.begin(),x.end());
#else
                auto& saved=g.saved[k];
                if(run<0 && !arm)saved.assign(x.begin(),x.end());
#endif
                else need(std::equal(x.begin(),x.end(),saved.begin(),saved.end()));
                size+=x.size();wire=hash(x,wire);
            }
            std::fill_n(restored.data(),g.n,0xcd);
            start=Clock::now();dp.run(jobs,Islands,false);dec+=ms(Clock::now()-start);
            size_t at=g.pos,next=0;
            for(size_t k=0;k<g.batch.count;++k){
                U code=g.batch.codes[k];
                auto index=(code&alias)?size_t(code^alias):next++;
                need(index<jobs.size());
                auto z=jobs[index].restored;
                need(z.size()<=g.pos+g.n-at && !std::memcmp(source.data()+at,z.data(),z.size()));
                at+=z.size();
            }
            need(at==g.pos+g.n && next==jobs.size());
        }
        need(hash(source)==digest);
        printf("%d,%d,%u,%zu,%.5f,%.5f,%llu,%llu,%llu\n",run,arm,workers,size,elapsed,dec,
               workers==1?ticks:0,digest,wire);
        fflush(stdout);
    }
    if(take){
        fprintf(stderr,"policy,continuation,result,probes,samples,ticks,baseline,bytes,back,interval,far\n");
        for(size_t k=0;k<total.size();k+=8){
            fprintf(stderr,"%zu,%zu,%zu",k/64,k/32%2,k/8%4);
            for(size_t j=0;j<8;++j)fprintf(stderr,",%llu",total[k+j]);
            fprintf(stderr,"\n");
        }
    }
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
