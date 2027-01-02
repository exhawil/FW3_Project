#pragma once
#include "outside.hpp"
namespace g4 {
#ifndef G4_CURVE
#define G4_CURVE 0
#endif
#ifndef G4_STEP
#define G4_STEP 2
#endif
constexpr u32 probes=4+2*G4_CURVE,pitch=frameBits/4;
#if defined(__CUDACC__)
__host__ __device__
#endif
constexpr u32 originProbe(u32 k) {return k<4?k*pitch+pitch/2:frameBits/2;}
#if defined(__CUDACC__)
__host__ __device__
#endif
constexpr int slope(u32 k) {return k<4?0:(1+int((k-4)/2))*(k&1?-G4_STEP:G4_STEP);}
struct Horizon {
    struct Pick {u32 ref,q,score;};
    Pick hit[probes]{};
};
void horizons(const Across &data,std::span<Horizon> ranks,std::span<const u8> eligible={});
struct Alignment {u32 current,ref,p,q;int step;u32 shift=0;};
constexpr u32 shiftBits=13;
static_assert((1u<<shiftBits)*64==frameBits);
inline Alignment recenter(Alignment h,std::span<const u32> depth,u32 ceiling) {
    if(h.step || (h.p>h.q?h.p-h.q:h.q-h.p)<4096) return h;
    const u32 right=h.q>h.p;
    if(!right && h.ref==0) return h;
    const u32 other=right?h.ref+1:h.ref-1;
    if(other>=h.current || depth[other]>=ceiling) return h;
    const u32 offset=((h.p>h.q?h.p-h.q:h.q-h.p)-1024)/64;
    if(right) {h.shift=offset;h.q-=offset*64;}
    else {--h.ref;h.shift=frameBits/64-offset;h.q+=offset*64;}
    return h;
}
#if defined(G4_PROPAGATE)
// A vote is a displacement in bits rather than a difference of frame
// numbers. A valid match can straddle a boundary in the reference.
inline void spread(std::span<Horizon> ranks) {
    const std::vector<Horizon> old(ranks.begin(),ranks.end());
    for(u32 i=1;i<ranks.size();++i) {
        u32 best=326;
        for(auto &a:old[i].hit) best=std::max(a.score,best);
        for(u32 j=i>4?i-4:1;j<std::min(u32(ranks.size()),i+5);++j) {
            if(i==j) continue;
            for(u32 k=0;k<4;++k) {
                const auto &a=old[j].hit[k];
                if(a.score<340 || a.ref>=j || i<j-a.ref) continue;
                const auto lag=(int64_t(j)-a.ref)*frameBits+originProbe(k)-a.q;
                u32 support=0;
                for(u32 l=i>4?i-4:1;l<std::min(u32(ranks.size()),i+5);++l) {
                    if(l==j) continue;
                    for(u32 z=0;z<4;++z) {
                        const auto &b=old[l].hit[z];
                        if(b.score<323) continue;
                        const auto d=(int64_t(l)-b.ref)*frameBits+originProbe(z)-b.q-lag;
                        if(d>=-4096 && d<=4096) {++support;break;}
                    }
                }
                if(!support) continue;
                const u32 dist=i<j?j-i:i-j;
                const auto estimated=std::min(353u,328u+support*4+(a.score-340)/4)-2*dist;
                if(estimated>best) {
                    best=estimated;
                    ranks[i].hit[k]={i-(j-a.ref),a.q,estimated};
                }
            }
        }
    }
}
#endif
struct SideMap {
    struct Hit {u32 q,score;};
    Hit tile[frameBits/1024]{};
#if defined(G4_DPATH)
    u8 lane[frameBits/1024][64]{};
#endif
};
void refine(const Across &data,std::span<const Alignment> a,std::span<SideMap> results);
}
