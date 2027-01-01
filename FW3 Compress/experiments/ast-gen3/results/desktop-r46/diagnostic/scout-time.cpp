#define wmain bench_entry
#include "bench.cpp"
#undef wmain
#include "stream.hpp"
int wmain(int argc,wchar_t** argv)try{
    need(argc==2);need(SetThreadAffinityMask(GetCurrentThread(),1));
    auto x=input(argv[1]);
    Batch batch;Counts stats;Scout scout;
    puts("trial,policy,group,ms,linked,removed,fingerprint");
    for(int r=-1;r<5;++r)for(int k=0;k<5;++k){
        int mode=(k+std::max(0,r))%5;
        for(size_t i=0;i<x.size();i+=groupBytes){
            batch.plan(Out(x).subspan(i,std::min(groupBytes,x.size()-i)),stats);
            auto jobs=std::span(batch.jobs);
            auto t=Clock::now();
            for(size_t j=0;j<jobs.size();j+=cohort){
                auto range=jobs.subspan(j,std::min(cohort,jobs.size()-j));
                if(!scanGroup(range,Full4))continue;
                auto noop=[](U){};
                switch(mode){
                case 0:scout.scan<509,true,true,true,true,16,4096>(range,noop);break;
                case 1:scout.scan<509,true,true,true,true,16,4096,0,0,false,32>(range,noop);break;
                case 2:scout.scan<509,true,true,true,true,16,4096,0,0,false,128>(range,noop);break;
                case 3:scout.scan<509,true,true,true,true,16,4096,8,128,false,128>(range,noop);break;
                case 4:scout.scan<769,true,true,true,true,16,4096,0,128,true>(range,noop);break;
                }
            }
            auto elapsed=ms(Clock::now()-t);
            uint64_t digest=0;U linked=0,removed=0;
            for(auto& j:jobs){
                auto& v=j.borrow;
                if(!v.count)continue;
                ++linked;removed+=v.length;
                v.validate(j.raw.size());
                digest=hash({(const B*)v.spans.data(),v.count*sizeof(Borrow)},digest);
            }
            printf("%d,%d,%zu,%.6f,%u,%u,%016llx\n",r,mode,i/groupBytes,elapsed,linked,removed,digest);
        }
    }
    return 0;
}catch(...){return 1;}
