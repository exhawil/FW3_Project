#include "engine.hpp"
#include "samples.hpp"
#include "lift.hpp"
namespace g4 {
void probe(Engine &e,const std::string &label,std::vector<Tape> x) {
    const u32 n=u32(x.size());
    std::vector<LiftSet> set(n);
    const double t=now();
    rankLift(x,set.data());
    const double t1=now();
    GpuTimes stats;
    const auto h=e.finder.run(x,{32,1,0},stats);
    std::vector<Hint> hints(n);
    learnPairs(x,h,hints);
    std::vector<u32> best(n),base(n),cost(n),pick(n),chosen(n);
    std::vector<Tape> b(n);
    e.cpu.work(n,[&](u32 i) {
        Work w;w.hint=hints[i];
        const auto p=e.compress(x[i],x[i],h[i],w);
        require(decode(p.data)==x[i]);
        best[i]=base[i]=u32(p.data.size());
        for(u32 k=1;k<12;++k) if(set[i].best[k].cost<set[i].best[pick[i]].cost) pick[i]=k;
    });
    std::printf("%s scan %.3f\n",label.c_str(),t1-t);
    for(u32 k=0;k<12;++k) {
        const double s=now();
        e.cpu.work(n,[&](u32 i) {b[i]=encodeLift(x[i],set[i].best[k].rule);});
        const double mid=now();
        u32 win=0,gain=0,extra=0;
        for(u32 i=0;i<n;++i) {
            const auto size=overhead+byteCount(b[i].n);
            if(k==pick[i]) chosen[i]=std::min(size,base[i]);
            if(size<base[i]) {++win;gain+=base[i]-size;}
            if(size<best[i]) {extra+=best[i]-size;best[i]=size;}
        }
        e.cpu.work(n,[&](u32 i){require(undoLift({0,x[i].n,0,std::move(b[i])})==x[i]);});
        std::printf(" %u %u %u %u %.1f %.1f\n",k,win,gain,extra,mid-s,now()-mid);
    }
    u32 a=0,d=0,c=0,wins=0,accepted=0;
    for(u32 i=0;i<n;++i) {
        a+=base[i];d+=best[i];c+=chosen[i];wins+=chosen[i]<base[i];
        const auto &option=set[i].best[pick[i]];
        if(option.cost<8*base[i]) ++accepted;
        if(chosen[i]<base[i] && wins<=12)
            std::printf(" hit %u w%u p%u d%u k%u %u %u\n",i,option.rule.w,option.rule.phase,option.rule.lag,
                        option.rule.kind,base[i],chosen[i]);
    }
    std::printf(" total %u best %u selected %u wins %u try %u\n",a,d,c,wins,accepted);
}
}
int main() try {
    using namespace g4;
    std::setvbuf(stdout,nullptr,_IONBF,0);
    Engine engine(20);
    std::vector<Tape> control;
    std::mt19937 rnd(7133521);
    for(u32 w=3;w<=32;++w) for(u32 lag:{1u,3u}) {
        const u32 phase=rnd()%w;
        auto x=noise(w*lag+phase,rnd());
        while(x.n+w<=frameBits) {
            const u32 prev=u32(x.at(x.n-w*lag));
            x.put(prev+u32(rnd()%9)-4,w);
        }
        control.push_back(std::move(x));
    }
    probe(engine,"control",std::move(control));
    for(u32 i=0;i<5;++i) probe(engine,groups[i],sample(i,0,96,9,31));
    std::puts("PASS");
} catch(const std::exception &e) {std::fprintf(stderr,"FAILED %s\n",e.what());return 1;}
