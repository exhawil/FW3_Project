#pragma once
#include "literal.hpp"
namespace g4 {
struct Tier { u32 small,medium,large,strength,left,right; };
constexpr Tier tiers[]{
    {4,9,13,4,0,0},{4,9,15,4,0,0},{4,9,15,24,0,0},{6,11,17,10,0,0},
    {4,9,15,8,3,0},{4,9,15,8,2,2},{3,6,9,20,0,0},{4,8,12,12,0,0},
    {3,7,15,8,0,3},{3,7,15,12,1,1},{4,9,15,1,0,0},{6,12,18,5,0,0}
};
#if defined(G4_MINIDIV)
// With numerator <= 2048*d+d/2 and d < 2048, a ceiling multiplier at 34
// bits overestimates by less than the distance to the next integer.
inline constexpr auto miniRecip=[] {
    std::array<u64,scale> table{};
    for(u32 i=1;i<table.size();++i) table[i]=((u64(1)<<34)+i-1)/i;
    return table;
}();
#endif
struct Vote {
    u16 z=0,n=0;
    u32 adjust(u32 prior,u32 weight) const {
        if(!n) return prior;
        const u32 d=n+weight;
#if defined(G4_MINIDIV)
        return u32((miniRecip[d]*(z*scale+prior*weight+d/2))>>34);
#else
        return quotient(z*scale+prior*weight+d/2,d);
#endif
    }
    void add(u32 b) {
        z+=u16(!b);
        if(++n==1024) {z=(z+1)>>1;n=512;}
    }
};
struct Blend {
    Tier tier;
    u32 prevDistance=0;
    std::vector<Vote> a,b,c;
    explicit Blend(u32 layer):tier(tiers[layer]),a(1u<<tier.small),b(1u<<tier.medium),c(1u<<tier.large) {}
    template<bool encode,class X,class IO>
    void code(IO &io,X &x,u32 p,u32 size,u32 next) {
        const u32 near=tier.large-tier.left-tier.right;
        u32 hist=VirtualPrefix::previous(x,p,std::max(tier.medium,near));
        const u32 shift=std::max(tier.medium,near)-1;
        const u32 mask=(1u<<shift)-1;
        for(u32 end=p+size;p<end;++p) {
            auto &s=a[hist>>(shift+1-tier.small)];
            auto &m=b[hist>>(shift+1-tier.medium)];
            u32 combo=hist>>(shift+1-near);
            combo=(combo<<tier.left)|VirtualPrefix::other(x,p,prevDistance,tier.left);
            combo=(combo<<tier.right)|VirtualPrefix::other(x,p,next,tier.right);
            auto &l=c[combo];
            const u32 f0=std::clamp(l.adjust(m.adjust(s.adjust(scale/2,2),tier.strength),tier.strength),1u,scale-1);
            u32 bit;
            if constexpr(encode) {
                bit=u32(x.w[p>>6]>>(p&63))&1;
                io.events.push_back(u16(f0+(bit<<probBits)));
            } else {
                bit=io.ans.pop(f0,io.r);
                x.put(bit,1);
            }
            s.add(bit);m.add(bit);l.add(bit);
            hist=((hist>>1)&mask)|(bit<<shift);
        }
    }
};
} // namespace g4
