#pragma once
#include "dictionary.hpp"

namespace g4 {
constexpr u32 examples=lagWords*64;
inline double hTerm(u32 n) {
    static const auto t=[] {
        std::array<double,examples+1> v{};
        for(u32 i=1;i<=examples;++i) v[i]=double(i)*std::log2(i);
        return v;
    }();
    return t[n];
}
inline double cost(Counts c) {
    return hTerm(c.n)-hTerm(c.zero)-hTerm(c.n-c.zero);
}
inline double checkLag(const Tape &x,u32 d) {
    Counts h[4]{};
    for(u32 j=0;j<lagWords;++j) {
        const u32 p=sampleAt(x.n,j);
        const u64 bits=x.at(p),prev=x.at(p-1),past=x.at(p-d);
        for(u32 k=0;k<4;++k) {
            const u64 mask=(k&1?past:~past)&(k&2?prev:~prev);
            h[k].n+=std::popcount(mask);
            h[k].zero+=std::popcount(mask&~bits);
        }
    }
    auto merge=[](Counts a,Counts b) {return Counts{a.n+b.n,a.zero+b.zero};};
    const double raw=cost(merge(merge(h[0],h[1]),merge(h[2],h[3])));
    const double local=cost(merge(h[0],h[1]))+cost(merge(h[2],h[3]));
    const double lag=cost(merge(h[0],h[2]))+cost(merge(h[1],h[3]));
    const double both=cost(h[0])+cost(h[1])+cost(h[2])+cost(h[3]);
    return std::max({0.,raw-lag,local-both-0.75});
}
struct Choice {
    Key key;
    Key full;
    u32 bestLag=0;
    double saved=0;
};
inline Choice choose(const Tape &x,const Lags &candidates) {
    require(x.n>=73728);
    std::vector<u32> dist;
    auto add=[&](u32 d) {
        if(d && d<=maxDist && std::find(dist.begin(),dist.end(),d)==dist.end()) dist.push_back(d);
    };
    for(u32 d=1;d<=12;++d) add(d);
    for(auto c:candidates.list) add(c.distance);
    for(u32 i=0;i<4;++i) {
        const u32 d=candidates.list[i].distance;
        add(d-1);add(d+1);add(d*2);
    }
    const u32 n=u32(dist.size());
    std::vector<u8> features((n+1)*examples);
    for(u32 i=0;i<=n;++i) for(u32 j=0;j<lagWords;++j) {
        const u64 word=x.at(sampleAt(x.n,j)-(i==n?0:dist[i]));
        for(u32 k=0;k<64;++k) features[examples*i+64*j+k]=u8((word>>k)&1);
    }
    auto y=features.data()+n*examples;
    std::array<u16,examples> key{};
    std::array<Counts,entryCount> counts{};
    Choice out;
    out.bestLag=candidates.list[0].distance;
    double last=double(examples);
    for(u32 depth=0;depth<maxTaps;++depth) {
        double best=double(examples)+1;
        u32 idx=0;
        const u32 groups=2u<<depth;
        for(u32 j=0;j<n;++j) {
            if(out.full.has(dist[j])) continue;
            const u8 *column=features.data()+j*examples;
            std::fill_n(counts.data(),groups,Counts{});
            for(u32 i=0;i<examples;++i) {
                Counts &c=counts[key[i]*2+column[i]];
                ++c.n;c.zero+=1-y[i];
            }
            double loss=0;
            for(u32 k=0;k<groups;++k) loss+=cost(counts[k]);
            if(loss<best) {best=loss;idx=j;}
        }
        const u8 *selected=features.data()+idx*examples;
        for(u32 i=0;i<examples;++i) key[i]=u16(key[i]*2+selected[i]);
        out.full.add(dist[idx]);
        const double penalized=best+1.18*(groups-1)+0.35*(depth+1);
        if(penalized<last) {
            out.key=out.full;last=penalized;
            out.saved=examples-last;
        }
    }
    return out;
}
} // namespace g4
