#pragma once
#include "compact.hpp"
namespace g4 {
// Emit only the selected runs on pass one. On pass two the next retained
// run is already known. No addresses of individual missing bits are sent.
struct Puncture {
    u32 log, stride, prior, method;
    bool valid() const {return log<=6 && stride<=2 && prior<std::size(compactRules) && method<4;}
};
inline u32 dilate10(u32 w) {
    w&=1023;
    w=(w|(w<<8))&0x00ff00ff;
    w=(w|(w<<4))&0x0f0f0f0f;
    w=(w|(w<<2))&0x33333333;
    w=(w|(w<<1))&0x55555555;
    return w;
}
struct HistoryModel {
    Prior r;
    std::vector<Vote> a,b;
    std::vector<u8> c;
    const Palette &lut;
    explicit HistoryModel(Prior rule):r(rule),a(1u<<r.a),b(1u<<r.b),c(1u<<r.c),
        lut(palettes[std::countr_zero(r.high)]) {}
    template<bool encode,class IO> u32 code(IO &io,u32 key,u32 bit) {
        auto &s=a[key&(a.size()-1)],&m=b[key&(b.size()-1)];
        auto &v=c[key&(c.size()-1)];
        const auto f=lut[v];
        const auto p=std::clamp(f.apply(m.adjust(s.adjust(scale/2,r.base),r.middle)),1u,scale-1);
        if constexpr(encode) io.events.push_back(u16(p+(bit<<probBits)));
        else bit=io.ans.pop(p,io.r);
        s.add(bit);m.add(bit);v=f.next[bit];return bit;
    }
};
template<bool encode,class IO> void restoreHoles(IO &io,Tape &x,u32 n,Puncture m) {
    const u32 gap=1u<<m.log, step=gap<<(m.stride+1), left=step-gap;
    const auto rule=compactRules[m.prior];
    u32 state=0;
    auto at=[&](u32 p) {return u32(x.w[p>>6]>>(p&63))&1u;};
    auto put=[&](u32 p,u32 b) {x.w[p>>6]|=u64(b)<<(p&63);};
    {
        HistoryModel h(rule);
        for(u32 s=0;s<n;s+=step) for(u32 i=s,end=std::min(n,s+left);i<end;++i) {
            const auto bit=h.code<encode>(io,state,encode?at(i):0u);
            if constexpr(!encode) put(i,bit);
            state=state*2+bit;
        }
    }
    HistoryModel h(rule);
    state=0;
    for(u32 s=0;s<n;s+=step) {
        const u32 mid=std::min(n,s+left),end=std::min(n,s+step);
        for(u32 i=mid-std::min(20u,mid-s);i<mid;++i) state=state*2+at(i);
        if(mid==end) break;
        u32 future=u32(x.at(end)&lo(std::min(20u,left)));
        for(u32 i=mid;i<end;++i) {
            const u32 key=m.method==0?state:m.method==1?dilate10(state)|(dilate10(future)<<1):
                m.method==2?(state&0xff)|((future&63)<<8)|((state>>8)<<14):
                (end-i<=4?dilate10(state)|(dilate10(future)<<1):state);
            const u32 bit=h.code<encode>(io,key,encode?at(i):0u);
            if constexpr(!encode) put(i,bit);
            state=state*2+bit;
        }
    }
    x.n=n;
}
inline Tape puncture(Tape x,Puncture m) {
    require(m.valid());
    Tape out(x.n);out.put(m.log,3);out.put(m.stride,2);out.put(m.prior,4);out.put(m.method,2);
    Decisions io;io.events.reserve(x.n);
    restoreHoles<true>(io,x,x.n,m);
    io.finish(out);
    return out;
}
inline Tape unpuncture(const Envelope &e) {
    Tape x(e.n);Reader r{e.body};
    Puncture m{r.get(3),r.get(2),r.get(4),r.get(2)};require(m.valid());
    Restore io(r);
    restoreHoles<false>(io,x,e.n,m);
    io.ans.finish(r);
    return x;
}
}
