#define wmain bench_entry
#include "bench.cpp"
#undef wmain
#include "stream.hpp"
#include "route-signals.hpp"
using Input=View;
#include "../ast-research/profile.hpp"
int wmain(int argc,wchar_t** argv)try{
    need(argc==2);
    auto x=input(argv[1]);Counts stats;
    puts("pos,n,profile,words,pairs,chains,ascii,low,zeros,run");
    for(size_t i=0;i<x.size();i+=groupBytes){
        auto data=Out(x).subspan(i,std::min(groupBytes,x.size()-i));
        Batch batch; batch.plan(data,stats);
        for(auto& j:batch.jobs){
            auto s=j.raw;if(s.size()<128)continue;
            auto e=echoes(s);
            printf("%zu,%zu,%u,%u,%u,%u,%u,%u,%u,%u\n",size_t(s.data()-x.data()),s.size(),selectProfile(s),
                   e.words,e.pairs,e.chains,e.ascii,e.low,e.zeros,e.run);
        }
    }
    return 0;
}catch(...){return 1;}
