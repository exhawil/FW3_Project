#pragma once
#include "blend.hpp"
namespace g4 {
// The two histories offer different evidence for the same bit. Transfer
// confidence in the shorter one as pseudo-observations in the longer one.
struct Prior {
    u32 a,b,c,base,middle,high;
};
constexpr Prior priors[]{
    {0, 0, 0,128,  0,  0}, {3, 0, 0,128,  0,  0}, {7, 0, 0,128,  0,  0},
    {9, 0, 0,128,  0,  0}, {12,0, 0,128,  0,  0}, {15,0, 0,128,  0,  0},
    {2, 7, 0, 32, 32,  0}, {3, 9, 0,128, 64,  0}, {4,11, 0,128, 64,  0},
    {4,12, 0,256,128,  0}, {4,14, 0,128, 64,  0}, {4, 9,15,  2,  4,  4},
    {4, 9,15,  8, 16, 16}, {4, 9,15, 16, 32, 32}, {4, 9,15, 64, 64, 64},
    {4, 9,15,128,128,128}, {4, 9,15,512,256,256}, {6,12,18,  8, 16, 16},
    {6,12,18, 32, 32, 32}, {6,12,18,128,128,128}, {4, 9,14,128, 64, 16},
    {3, 8,12,256,128, 32}, {3, 7,12,128,256, 64}, {4,11,16, 64, 64,  8},
    {2, 6,10,512,512,256}, {3, 8,13,512,256, 64}, {5, 9,14, 32, 16,  8},
    {6,13,20, 16, 16, 16}, {6,13,20,128, 48, 48}, {6,13,20,256,128,128},
    {4,12,20, 16, 16,  8}, {6,13,20, 16,  8,  4}
};
template<bool encode,class X,class IO> void priorBits(IO &io,X &x,u32 n,Prior rule) {
    std::vector<Vote> a(1u<<rule.a),b(1u<<rule.b),c(1u<<rule.c);
    const u32 width=std::max({1u,rule.a,rule.b,rule.c});
    const u32 sub0=width-rule.a,sub1=width-rule.b,sub2=width-rule.c;
    u32 history=0;
    for(u32 j=0;j<wordCount(n);++j) {
        u64 value=0;
        if constexpr(encode) value=x.w[j];
        const u32 bits=std::min(n-64*j,64u);
        for(u32 k=0;k<bits;++k) {
            auto &s=a[history>>sub0];
            auto &m=b[history>>sub1];
            auto &l=c[history>>sub2];
            u32 p=s.adjust(scale/2,rule.base);
            if(rule.middle) p=m.adjust(p,rule.middle);
            if(rule.high) p=l.adjust(p,rule.high);
            p=std::clamp(p,1u,scale-1);
            u32 bit;
            if constexpr(encode) {
                bit=(value>>k)&1;
                io.events.push_back(u16(p+(bit<<probBits)));
            } else {
                bit=io.ans.pop(p,io.r);
                value|=u64(bit)<<k;
            }
            s.add(bit);
            if(rule.middle) m.add(bit);
            if(rule.high) l.add(bit);
            history=(history>>1)|(bit<<(width-1));
        }
        if constexpr(!encode) x.put(value,bits);
    }
}
inline Tape learnPrior(const Tape &x,u32 id) {
    require(id<std::size(priors));
    Tape b(x.n);b.put(id,5);
    Decisions io;io.events.reserve(x.n);
    priorBits<true>(io,x,x.n,priors[id]);
    io.finish(b);return b;
}
inline Tape undoPrior(const Envelope &e) {
    Tape out(e.n);Reader r{e.body};
    const u32 id=r.get(5);
    require(id<std::size(priors));
    Restore io(r);
    priorBits<false>(io,out,e.n,priors[id]);
    io.ans.finish(r);return out;
}
}
