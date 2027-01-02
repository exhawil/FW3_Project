#include "compact.hpp"
#include "team.hpp"
#include "samples.hpp"
#include <numeric>
namespace g4 {
void run(Team &team,const fs::path &path) {
    const u32 size=byteCount(frameBits);
    const u32 count=std::min(80u,u32(fs::file_size(path)/size));
    require(count);
    std::vector<Tape> data(count),body(count);
    for(u32 i=0;i<count;++i) {
        const u64 pos=(fs::file_size(path)-size)*i/count;
        data[i]=Tape::read(load(path,pos,size),0,frameBits);
    }
    std::vector<u32> best(count,size+overhead),id(count,32);
    std::vector<u32> first(count),second(count);
    std::printf("%s %u\n",path.stem().string().c_str(),size*count);
#if defined(G4_COMPACT)
    const auto rules=std::size(compactRules);
#else
    const auto rules=std::size(priors);
#endif
    for(u32 rule=0;rule<rules;++rule) {
        const double t=now();
#if defined(G4_COMPACT)
        team.work(count,[&](u32 i){body[i]=compact(data[i],rule);});
#else
        team.work(count,[&](u32 i){body[i]=learnPrior(data[i],rule);});
#endif
        const double t1=now();
        u32 sum=0,win=0,reduced=0,extra=0;
        for(u32 i=0;i<count;++i) {
            const u32 len=overhead+byteCount(body[i].n);
            if(rule==5) first[i]=len;
            if(rule==10) second[i]=len;
            sum+=len;
            if(len<size+overhead) {++win;reduced+=size+overhead-len;}
            if(best[i]>len) {extra+=best[i]-len;best[i]=len;id[i]=rule;}
        }
        const double t2=now();
        team.work(count,[&](u32 i) {
#if defined(G4_COMPACT)
            auto x=undoCompact(Envelope{0,frameBits,0,std::move(body[i])});
#else
            auto x=undoPrior(Envelope{0,frameBits,0,std::move(body[i])});
#endif
            require(x==data[i]);
        });
        std::printf(" %u %u %u %u %u %.1f %.1f\n",rule,sum,win,reduced,extra,t1-t,now()-t2);
    }
    std::printf(" best %u\n",std::accumulate(best.begin(),best.end(),0u));
    for(u32 j=0;j<=32;++j) {
        const auto k=std::count(id.begin(),id.end(),j);
        if(k) std::printf("  %u %u\n",j,u32(k));
    }
#if defined(G4_CORRELATE)
    std::array<u32,12> cases{},high{},low{},extra{};
    for(u32 i=0;i<count;++i) {
        const int c=correlation(data[i]);
        const u32 k=std::min(11u,u32(std::bit_width(u32(std::max(c,0)))));
        ++cases[k];
        const auto f=std::min(first[i],size+overhead),s=std::min(second[i],size+overhead);
        high[k]+=s>f?s-f:0;low[k]+=s<f?f-s:0;extra[k]+=std::min(f,s)-best[i];
    }
    for(u32 k=0;k<12;++k) if(cases[k])
        std::printf(" corr %u %u %u %u %u\n",k,cases[k],high[k],low[k],extra[k]);
#endif
}
}
int main(int argc,char **argv) try {
    using namespace g4;
    std::setvbuf(stdout,nullptr,_IONBF,0);
    Team cpu(20);
    for(int i=1;i<argc;++i) run(cpu,argv[i]);
    std::puts("PASS");
} catch(const std::exception &e) {std::fprintf(stderr,"FAILED %s\n",e.what());return 1;}
