#include "bridge.hpp"
#include "samples.hpp"
#include "parallel.hpp"
#include <memory>
#include <iomanip>
#include <iostream>
#include <sstream>
namespace g4 {
constexpr u32 capacity=96;
inline Tape disguised(Rule r,u64 seed,u32 n,u32 percent) {
    std::mt19937_64 rng(seed);
    const u64 pat=rng();
    Tape x(n);
    PhaseClock c;
    while(x.n<n) {
        const u32 b=u32(((pat>>c.phase)&1)^(rng()%100>=percent));
        x.put(b,1);
        c.consume(r,b);
    }
    return x;
}
// A separate implementation counts bits at their physical positions in
// the materialized expansion and verifies that deleting replicas is exact.
inline void materialize(const Tape &x,const Fit &f) {
    const auto &m=f.table.m;
    const Rule &r=m.rule;
    Tape expanded,removed;
    u32 state=0;
    for(u32 i=0;i<x.n;++i) {
        const u32 b=x.at(i)&1;
        const u32 context=m.order?(state>>(12-m.order)):0;
        require(f.idx[i]==(expanded.n%r.period)*(1u<<m.order)+context);
        expanded.put(b,1);
        removed.put(expanded.at(expanded.n-1),1);
        state=(state>>1)|(b<<11);
        if(r.tag) {
            const u32 k=std::bit_width(r.tag)-1;
            if((state>>(12-k))+(1u<<k)==r.tag) {
                const u32 fill=r.extra==r.period?(r.period-expanded.n%r.period)%r.period:r.extra;
                expanded.put(b?~0ull:0,fill);
            }
        }
    }
    require(x==removed && expanded.n==x.n+f.added);
}
inline float score(const Tape &x,Rule r) {
    const u32 n=std::min(x.n,4096u);
    u32 h[64][2]{};
    PhaseClock c;
    for(u32 i=0;i<n;++i) {
        const u32 b=x.at(i)&1;
        ++h[c.phase][b];
        c.consume(r,b);
    }
    auto term=[](double d) {return d?d*std::log2(d):0.;};
    double v=n-1.25*(r.period-1);
    for(auto &pair:h) v+=term(pair[0])+term(pair[1])-term(pair[0]+pair[1]);
    return float(v);
}
void checkRanks(const Tape &x,const Ranking &g) {
    for(auto *family:{g.pace,g.extend}) for(u32 j=0;j<ranks;++j) {
        const auto &q=family[j];
        require(q.r.valid() && (j==0 || family[j-1].score>=q.score));
        if(std::abs(score(x,q.r)-q.score)>0.05) throw std::runtime_error("rank score");
    }
}
struct Values {
    u32 direct=0,history=0,pace=0,extended=0,without=0,with=0,added=0,saves=0;
    Model rule;
    u32 links=0;
    u32 tried=0;
};
void probe(const Tape &x,const Ranking &guesses,const Index &ix,Values &v) {
    checkRanks(x,guesses);
    Fit scratch;
    Packet raw=seal(x,x,Raw);
    auto measure=[&](Model model,u32 &target,bool augmented) {
        ++v.tried;
        fit(x,model,scratch);
        if(scratch.bits>x.n+64) return;
        const Tape code=encodePhase(x,scratch);
        if(code.n>=x.n) return;
        const Packet p=seal(x,code,Phase);
        const auto output=decode(p.data);
        require(output==x && output.bytes()==x.bytes());
        const u32 total=u32(p.data.size());
        if(total<target) {
            target=total;
            if(augmented) {
                v.rule=model;v.added=scratch.added;
            }
        }
    };
    v.direct=v.history=v.pace=v.extended=u32(raw.data.size());
    for(u32 m:{Exact,Delta,Bridge}) {
        Trace traces;
        auto a=links(x,ix,m,traces);
        require(decode(a.data)==x);
        v.direct=std::min(v.direct,u32(a.data.size()));
    }
    for(u32 k:{0,1,2,3,4,6,8,10,12}) measure({{},k},v.history,false);
    for(auto *family:{guesses.pace,guesses.extend}) {
        for(u32 j=0;j<ranks;++j) {
            const bool ext=family==guesses.extend;
            const Rule r=family[j].r;
            for(u32 order:{0,2,5}) measure({r,order},ext?v.extended:v.pace,ext);
        }
    }
    v.without=std::min({v.direct,v.history,v.pace});
    v.with=std::min(v.without,v.extended);
    v.saves=v.without-v.with;
    if(v.saves) {
        fit(x,v.rule,scratch);
        materialize(x,scratch);
    }
}
void study(const char *name,const std::vector<Tape> &x) {
    u32 n=u32(x.size());
    auto ix=std::make_unique<Index[]>(n);
    std::vector<Ranking> guesses(n);
    std::vector<Values> v(n);
    ScanMs ms;GpuTimes gpu;
    gpuIndex(x,ix.get(),gpu);
    const double t=now();
    clockRank(x,guesses.data(),ms);
    const double t1=now();
    parallel(n,20,[&](u32 i) {probe(x[i],guesses[i],ix[i],v[i]);});
    const double t2=now();
    u64 total=0,d=0,h=0,p=0,e=0,a=0,b=0,count=0,withBits=0,events=0;
    u32 top=0;
    for(u32 i=0;i<n;++i) {
        const auto &q=v[i];
        total+=byteCount(x[i].n);
        d+=q.direct;h+=q.history;p+=q.pace;e+=q.extended;
        a+=q.without;b+=q.with;count+=q.with<q.without;
        withBits+=q.extended<std::min(q.pace,q.history);
        if(q.with<q.without) events+=q.added;
        if(q.saves>v[top].saves) top=i;
    }
    std::printf("%s %llu L=%llu H=%llu P=%llu E=%llu\n",name,total,d,h,p,e);
    std::printf("  old=%llu new=%llu saved=%llu wins=%llu/%llu added=%llu\n",a,b,a-b,count,withBits,events);
    const auto &s=v[top];const auto &r=s.rule.rule;
    std::printf("  best=%u:%u rule=%u,%u,+%u k%u scan=%.3f test=%.1f\n",
                top,s.saves,r.period,r.tag,r.extra,s.rule.order,t1-t,t2-t1);
}
void testRank() {
    ScanMs ms;
    for(const auto &r:{Rule{13,5,1},Rule{17,18,2},Rule{37,25,36},Rule{11,21,11}}) {
        std::vector<Tape> a;
        const auto x=disguised(r,837171+r.period,524281,89);
        for(u32 j=0;j<16;++j) a.push_back(shifted(x,j%8,j>=8));
        Ranking g[16]{};
        clockRank(a,g,ms);
        Bytes data;
        for(u32 i=0;i<16;++i) {
            checkRanks(a[i],g[i]);
            require(!std::memcmp(&g[0],&g[i],sizeof(Ranking)));
            Fit f;fit(a[i],{g[i].extend[0].r,0},f);
            materialize(a[i],f);
            const auto payload=encodePhase(a[i],f);
            const auto p=seal(x,payload,Phase);
            require(decode(p.data)==x);
            if(!i) data=p.data;
            require(data==p.data);
        }
        const auto &q=g[0].extend[0].r;
        std::printf("rank %u %u +%u found %u %u +%u\n",r.period,r.tag,r.extra,q.period,q.tag,q.extra);
        study("planted",{x});
    }
}
}
int main() try {
    using namespace g4;
    std::setvbuf(stdout,nullptr,_IONBF,0);
    gpuStart(capacity);clockStart(capacity);
    testRank();
    for(u32 i=0;i<4;++i) study(groups[i].c_str(),sample(i,0,capacity,9,31));
    clockStop();gpuStop();
    std::puts("PASS");
} catch(const std::exception &e) {std::fprintf(stderr,"FAILED %s\n",e.what());return 1;}
