#include "bridge.hpp"
#include "samples.hpp"
#include "parallel.hpp"
#include <memory>
namespace g4 {
constexpr u32 capacity=96;
struct Results {
    u32 original=0,bytes[Sets]{};
    Evidence stats[Sets]{};
    double ms[Sets]{};
};
Tape bothWays(u32 seed,u32 type) {
    Tape t=noise(frameBits/2,seed);
    const u32 origin=t.n;
    std::mt19937 rng(seed);
    u32 p=0;
    while(p+1024<origin) {
        u32 n=79+rng()%241;
        t.append(t,p,n);p+=n;
        if(type==0) ++p;
        else if(type==1) t.put(~t.at(p),1);
        else if(type==2) {t.put(~t.at(p),1);++p;}
        else if(type==3) {
            const bool forward=rng()&1;
            if(forward) ++p;
            else t.put(~t.at(p),1);
            n=6+rng()%20;
            t.append(t,p,n);p+=n;
            if(!forward) ++p;
            else t.put(~t.at(p),1);
        } else {
            u32 a=1+rng()%12,b=1+rng()%11;
            t.put(~t.at(p),1);
            t.put(rng(),b-1);p+=a;
        }
    }
    if(t.n>frameBits) return Tape::read(t.bytes(),0,frameBits);
    return t;
}
void testOne(const Tape &x,const Index &ix,Results &r) {
    r.original=byteCount(x.n);
    for(u32 j=0;j<Sets;++j) {
        const double start=now();
        auto out=pathCode(x,ix,EditSet(j),r.stats[j]);
        if((j==Monotone || j==MonoReuse) && r.stats[j].dual) throw std::runtime_error("reversal");
        if((j==Separate || j==SeparateReuse) && r.stats[j].unequal) throw std::runtime_error("coupling");
        auto p=byteCount(out.n)>=r.original?seal(x,x,Raw):seal(x,out,Layers);
        r.ms[j]=now()-start;
        r.bytes[j]=u32(p.data.size());
        const auto decoded=decode(p.data);
        require(decoded==x && decoded.bytes()==x.bytes());
    }
}
void run(const char *label,const std::vector<Tape> &x) {
    u32 n=u32(x.size());
    auto ix=std::make_unique<Index[]>(n);
    std::vector<Results> result(n);
    GpuTimes ms;
    gpuIndex(x,ix.get(),ms);
    parallel(n,20,[&](u32 i){testOne(x[i],ix[i],result[i]);});
    u64 totals[Sets]{},original=0,solo=0,best=0,dual=0,fwd=0,rev=0,unequal=0,reused=0;
    u64 anyOne=0,noReverse=0,noPair=0,all=0,noMemo=0;
    u32 revWins=0,pairWins=0;
    u32 won=0;
    double times[6]{};
    for(auto &v:result) {
        original+=v.original;
        for(u32 j=0;j<Sets;++j) {
            totals[j]+=v.bytes[j];if(j<6) times[j]+=v.ms[j];
        }
        const auto simple=*std::min_element(v.bytes,v.bytes+4),joint=*std::min_element(v.bytes,v.bytes+6);
        solo+=simple;best+=joint;won+=joint<simple;
        const u32 one=std::min({simple,v.bytes[AddReuse],v.bytes[CutReuse],v.bytes[ChangeReuse]});
        const u32 flat=std::min({one,v.bytes[Monotone],v.bytes[MonoReuse]});
        const u32 pair=std::min({one,v.bytes[Separate],v.bytes[SeparateReuse]});
        const u32 final=*std::min_element(v.bytes,v.bytes+Sets);
        anyOne+=one;noReverse+=flat;noPair+=pair;all+=final;
        noMemo+=std::min({simple,v.bytes[Monotone],v.bytes[Separate],v.bytes[Joint]});
        revWins+=final<flat;pairWins+=final<pair;
        const auto &q=v.stats[4];
        dual+=q.dual;fwd+=q.forward;rev+=q.reverse;
        unequal+=q.unequal;reused+=v.stats[5].reused;
    }
    std::printf("%s %llu\n",label,original);
    for(u32 j=0;j<6;++j) std::printf(" %llu",totals[j]);
    std::printf("\n solo=%llu joint=%llu save=%llu wins=%u\n",solo,best,solo-best,won);
    std::printf(" dual=%llu fwd=%llu rev=%llu ab=%llu reuse=%llu\n",dual,fwd,rev,unequal,reused);
    std::printf(" one=%llu flat=%llu split=%llu all=%llu\n",anyOne,noReverse,noPair,all);
    std::printf(" flip=%llu/%u pair=%llu/%u memo=%llu\n",noReverse-all,revWins,noPair-all,pairWins,noMemo-all);
    for(auto t:times) std::printf(" %.1f",t);
    std::puts("");
}
}
int main() try {
    using namespace g4;
    std::setvbuf(stdout,nullptr,_IONBF,0);
    gpuStart(capacity);
    for(u32 i=0;i<5;++i) run(("case"+std::to_string(i)).c_str(),{bothWays(113+i,i)});
    for(u32 i=0;i<4;++i) run(groups[i].c_str(),sample(i,0,capacity,9,31));
    gpuStop();
    std::puts("PASS");
} catch(const std::exception &e) {std::fprintf(stderr,"FAILED %s\n",e.what());return 1;}
