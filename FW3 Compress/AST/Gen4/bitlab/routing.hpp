#pragma once
#include "synthetic.hpp"
#include "alphabet.hpp"
namespace g4 {
inline Alphabet occupancy(const Tape &x) {
    std::array<u16,alphabetSize> hit{};
    u32 tag=0;
    Alphabet best{};
    double highest=0;
    for(u32 w=2;w<=maxWidth;++w) {
        const u32 n=1u<<w,step=w*n;
        if(step>x.n) break;
        for(u32 phase=0;phase<w && step+phase<=x.n;++phase) {
            u32 old=0;
            const u32 probe=std::min(3u,(x.n-phase)/step);
            bool ok=true;
            for(u32 trial=0;trial<probe && ok;++trial) {
                ++tag;
                u32 same=0;
                const u32 k=phase+(trial*step);
                for(u32 j=0;j<n;++j) {
                    const u32 v=u32(x.at(k+w*j))&(n-1);
                    if(hit[v]==tag && ++same>n/12) {ok=false;break;}
                    hit[v]=u16(tag);
                }
                old+=same;
            }
            if(!ok) continue;
            const double score=(1.-double(old)*9./(n*probe))/w;
            if(score>highest) {highest=score;best={w,phase};}
        }
    }
    return best;
}
inline bool quiet(const Tape &x,const Plan &p) {
    if(x.n<16384 || !p.steps.empty()) return false;
    u32 covered=0;
    for(auto &m:p.phrases) {
        if(m.length>55) return false;
        covered+=m.length;
    }
    if(covered>x.n/128) return false;
    // A cheap safeguard for local bias and serial correlation when the
    // reference dictionary finds no usable phrases.
    u32 ones=0,changes=0;
    for(u32 j=0;j<256;++j) {
        const u32 p0=j*(x.n-65)/255;
        const auto v=x.at(p0);
        ones+=std::popcount(v);changes+=std::popcount(v^x.at(p0+1));
    }
    auto weak=[](u32 v){return v>=8192-192 && v<=8192+192;};
    return weak(ones) && weak(changes);
}
struct Hint {PairLaw pair;};
#if defined(G4_GPU)
inline void learnPairs(std::span<Tape> x,const Hits *h,std::span<Hint> out) {
    std::vector<Tape> subset;
    std::vector<u32> index;
    for(u32 i=0;i<x.size();++i) {
        if(x[i].n<16384) continue;
        u32 hits=0;
        for(u32 j=0;j<(x[i].n+31)/32;++j) hits+=h[i].v[j]!=0;
        if(hits>x[i].n/512) continue;
        subset.push_back(std::move(x[i]));index.push_back(i);
    }
    if(subset.empty()) return;
    std::vector<PairRank> ranked(subset.size());
    pairSearch(subset,ranked.data());
    for(u32 k=0;k<subset.size();++k) {
        x[index[k]]=std::move(subset[k]);
        out[index[k]].pair=ranked[k].duo;
    }
}
#endif
} // namespace g4
