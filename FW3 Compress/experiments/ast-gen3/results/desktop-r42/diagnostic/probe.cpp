#define wmain benchmark
#include "bench.cpp"
#undef wmain
#include "stream.hpp"
int wmain(int argc,wchar_t** argv)try{
    need(argc==2);
    auto x=input(argv[1]);
    Batch batch;Counts stats;Scout scout;
    puts("group,start,frames,trial,us,seeds,tags,other,prefix,witness,extended,constant,compared,found,covered");
    for(size_t i=0;i<x.size();i+=groupBytes){
        batch.plan(Out(x).subspan(i,std::min(groupBytes,x.size()-i)),stats);
        auto jobs=std::span(batch.jobs);
        for(size_t j=0;j<jobs.size();j+=cohort){
            auto span=jobs.subspan(j,std::min(cohort,jobs.size()-j));
            for(int trial=0;trial<3;++trial){
                std::fill_n(stages,12,0);
                auto a=Clock::now();
                if(scanGroup(span,Full4))scout.scan<509,true,true,true,true,16,4096>(span,[](U){});
                double us=ms(Clock::now()-a)*1000;
                printf("%zu,%zu,%zu,%d,%.4f",i/groupBytes,j,span.size(),trial,us);
                for(int k=0;k<10;++k)printf(",%zu",stages[k]);puts("");
            }
        }
    }
    return 0;
}catch(...){return 1;}
