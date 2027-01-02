#pragma once
#include "mirror.hpp"
namespace g4 {
struct Bearing {
    Mirror rule{};
    bool strong=false;
};
inline bool significant(const ScanResult &s) {
    return s.turn.valid() && s.score>=24576 && s.score-s.original>=8192;
}
// Neighboring frames vote on an absolute bit phase. This can bridge a
// weak region without inspecting the enclosing file or choosing a format.
template<class W,class H> void directions(std::span<Tape> base,std::span<Tape> rem,
                                          std::span<W> jobs,const H *hits) {
    std::vector<Tape> pending;
    std::vector<u32> index;
#if defined(G4_SAMPLE_TURN)
    std::vector<u32> valid;
#endif
    for(u32 i=0;i<rem.size();++i) {
        auto &b=jobs[i].cut.tier?base[i]:rem[i];
        if(b.n<65536 || rem[i].n*20<b.n*19) continue;
        u32 total=0;
        for(u32 j=0;j<(rem[i].n+31)/32;++j) total+=hits[i].v[j]!=0;
        if(total>rem[i].n/320) continue;
#if defined(G4_SAMPLE_TURN)
        valid.push_back(i);
        if((valid.size()-1)%G4_SAMPLE_TURN!=0) continue;
#endif
        index.push_back(i);pending.push_back(std::move(b));
    }
    if(pending.empty()) return;
    std::vector<ScanResult> ranks(pending.size());
    scanMirrors(pending,ranks.data());
#if defined(G4_SAMPLE_TURN)
    for(u32 k=0;k<index.size();++k) {
        const auto i=index[k];
        (jobs[i].cut.tier?base[i]:rem[i])=std::move(pending[k]);
    }
    for(const auto i:valid) {
        std::array<u16,528> support{};
        u32 best=0,winner=0;
        for(u32 j=0;j<index.size();++j) {
            if(!significant(ranks[j]) || std::max(i,index[j])-std::min(i,index[j])>3*G4_SAMPLE_TURN) continue;
            const auto [w,p]=ranks[j].turn;
            const auto id=w*(w-1)/2+(index[j]*frameBits+p)%w;
            if(++support[id]>best) {best=support[id];winner=j;}
        }
        if(best>=2 || (best && index.size()==1)) {
            const auto [w,p]=ranks[winner].turn;
            const u32 off=((index[winner]*frameBits+p)%w+w-(i*frameBits)%w)%w;
            jobs[i].orientation={{w,off},best>=2};
        }
    }
#else
    for(u32 k=0;k<index.size();++k) {
        const auto i=index[k];
        (jobs[i].cut.tier?base[i]:rem[i])=std::move(pending[k]);
        std::array<u16,528> support{};
        u32 best=0,winner=0;
        for(u32 j=k-std::min(k,5u);j<std::min(u32(index.size()),k+6);++j) {
            if(!significant(ranks[j]) || std::max(i,index[j])-std::min(i,index[j])>5) continue;
            const auto [w,p]=ranks[j].turn;
            const auto id=w*(w-1)/2+(index[j]*frameBits+p)%w;
            if(++support[id]>best) {best=support[id];winner=j;}
        }
        if(best>=3) {
            const auto [w,p]=ranks[winner].turn;
            const u32 off=((index[winner]*frameBits+p)%w+w-(i*frameBits)%w)%w;
            jobs[i].orientation={{w,off},true};
        } else if(significant(ranks[k])) jobs[i].orientation={ranks[k].turn,false};
    }
#endif
}
}
