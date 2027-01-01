// Memory benchmark of the file planner with independent read-only inputs.
// Include all framing and digests, exclude disk, assembly and verification.
#define wmain bench_entry
#include "bench.cpp"
#undef wmain
#include "stream.hpp"
#ifdef ROUTE_TRIAL
#include "route-run.hpp"
using Backend=RouteApi;
using Codec=RouteBase;
#else
using Backend=Api;
using Codec=DuoBase;
#endif
int wmain(int argc,wchar_t** argv)try{
    need(argc==6);Backend api(argv[1]);auto x=input(argv[2]);auto original=hash(x);
    unsigned width=std::stoul(argv[3]);int rounds=std::stoi(argv[4]);
    std::wstring arms=argv[5];need(rounds>0 && rounds<=32 && !arms.empty());
    if(width==1)need(SetThreadAffinityMask(GetCurrentThread(),1));
    Pool<Codec> pool(width,api);
    Packets buffers;Bytes restored(groupBytes);
    puts("threads,trial,policy,raw,bytes,plan_ms,pack_ms,unpack_ms,parts,links,source,wire");
    for(int t=-1;t<rounds;++t)for(size_t arm=0;arm<arms.size();++arm){
        U mode=arms[(arm+std::max(0,t))%arms.size()]-L'0';
#ifdef ROUTE_TRIAL
#ifdef SPARSE_TRIAL
        need(mode<=6);
        api.parallel=width>1;
#else
        need(mode<=4);
#endif
        api.arm=mode;
        constexpr bool regional=false;
#else
        need(mode<=1);
        bool regional=mode!=0;
#endif
        double plan=0,pack=0,unpack=0;size_t total=24,parts=0,links=0;
        auto tag=fileMagic^x.size();uint64_t fingerprint=0;
        Counts stats;Batch batch;
        for(size_t i=0;i<x.size();i+=groupBytes){
            auto data=Out(x).subspan(i,std::min(groupBytes,x.size()-i));
            auto a=Clock::now();
            if(regional)batch.plan<true>(data,stats);
            else batch.plan(data,stats);
            buffers.bind(batch.jobs);
            for(auto& j:batch.jobs){
                j.restored=Out(restored).subspan(j.raw.data()-data.data(),j.raw.size());
                j.disposable={};
            }
            auto b=Clock::now();
            pool.run(batch.jobs,Full4,true);
            size_t offset=0;total+=12+4*batch.count;parts+=batch.count;
            for(size_t k=0;k<batch.count;++k){
                auto& c=batch.codes[k];
                if(c&alias)continue;
                auto& j=batch.jobs[offset++];c=U(j.length);
                total+=c;links+=j.wire()[11]>=Linked;
            }
            tag=batch.stamp(tag);
            auto c=Clock::now();
            plan+=ms(b-a);pack+=ms(c-a);
            for(auto& j:batch.jobs)fingerprint=hash(j.wire(),fingerprint);
            std::fill_n(restored.data(),data.size(),0xcd);
            auto d=Clock::now();
            pool.run(batch.jobs,Islands,false);
            size_t pos=0,index=0;
            for(size_t k=0;k<batch.count;++k){
                auto code=batch.codes[k];auto& j=batch.jobs[code&alias?code^alias:index++];
                if(code&alias)std::memcpy(restored.data()+pos,j.restored.data(),j.restored.size());
                pos+=j.restored.size();
            }
            unpack+=ms(Clock::now()-d);
            need(pos==data.size() && !std::memcmp(restored.data(),data.data(),pos));
        }
        need(hash(x)==original);
        printf("%u,%d,%u,%zu,%zu,%.6f,%.6f,%.6f,%zu,%zu,%016llx,%016llx\n",width,t,mode,
               x.size(),total,plan,pack,unpack,parts,links,(unsigned long long)original,
               (unsigned long long)(fingerprint^tag));fflush(stdout);
    }
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
