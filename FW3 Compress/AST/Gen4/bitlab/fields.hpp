#pragma once
#include "phase.hpp"
#include "edits.hpp"
#include <memory>

namespace g4 {
struct Counter {
    u16 zeros=1,n=2;
    u32 freq() const {return quotient(zeros*scale+(n>>1),n);}
    void add(u32 bit) {
        zeros+=u16(bit==0);
        if(++n>=1024) {
            const u16 ones=u16(n-zeros);
            zeros=(zeros+1)>>1;
            n=zeros+((ones+1)>>1);
        }
    }
};
constexpr u32 fieldCells=8192;
struct Decisions {
    std::vector<u16> events;
    std::array<Counter,fieldCells> counts{};
    u32 bit(u32 node,u32 b) {
        auto &a=counts[node];
        events.push_back(u16(a.freq()+(b<<probBits)));
        a.add(b);return b;
    }
    void finish(Tape &dst) {
#if defined(G4_FASTANS) && defined(G4_RECIP)
        if(events.size()>=4096) {
            // A backwards array avoids two arbitrary-bit operations per
            // normalization. The emitted states and digits are identical.
            constexpr u32 mask=scale-1;
            static_assert(digit==15 && scale==2048);
            const auto n=u32(events.size());
            auto d=std::make_unique_for_overwrite<u16[]>(n+1);
            u32 j=n,x=floorState;
            for(auto i=n;i;) {
                const u32 symbol=events[--i];
                const auto b=symbol>>probBits,z=symbol&mask;
                const auto f=b?scale-z:z;
                const auto r=reciprocals[f];
                const u32 normalize=x>=f*((floorState>>probBits)<<digit);
#if G4_FASTANS==2
                d[j]=u16(x&32767);j-=normalize;x>>=15*normalize;
#else
                if(normalize) {d[j--]=u16(x&32767);x>>=15;}
#endif
                x+=u32((r.factor*x)>>r.shift)*(scale-f)+(b?z:0);
            }
            dst.put(x,31);
            ++j;
            for(;j+3<=n;j+=4) dst.put(d[j]|(u64(d[j+1])<<15)|(u64(d[j+2])<<30)|(u64(d[j+3])<<45),60);
            for(;j<=n;++j) dst.put(d[j],15);
            return;
        }
#endif
        WriterANS w(u32(events.size()));
        for(size_t i=events.size();i;) {
            const auto e=events[--i];
            w.push(e>>probBits,e&(scale-1));
        }
        w.finish(dst);
    }
};
struct Restore {
    Reader &r;
    ReaderANS ans;
    std::array<Counter,fieldCells> counts{};
    explicit Restore(Reader &src) : r(src),ans(r) {}
    u32 bit(u32 node,u32) {
        auto &a=counts[node];
        u32 b=ans.pop(a.freq(),r);
        a.add(b);return b;
    }
};
// The same integer model and state evolution run in both directions.
template<class D> inline u32 number(D &io,u32 kind,u32 v=0) {
    constexpr bool encode=std::is_same_v<D,Decisions>;
    const u32 base=128*kind;
    const u32 l=encode?std::bit_width(v+1)-1:0;
    u32 k=0;
    while(io.bit(base+k,k<l)) {++k;require(k<=19);}
    u32 z=1;
    for(u32 t=k;t;--t) {
        const u32 depth=k-t;
        const u32 local=depth<4?z:16+std::min(depth-4,7u);
        const u32 ctx=base+24+24*std::min(3u,k/3)+local;
        z=2*z+io.bit(ctx,((v+1)>>(t-1))&1);
    }
    return z-1;
}
struct Positions {
    u32 d[8]{};
    u32 find(u32 v) const {
        for(u32 i=0;i<8;++i) if(d[i]==v) return i;
        return 8;
    }
    void move(u32 v) {
        for(u32 i=std::min(7u,find(v));i>0;--i) d[i]=d[i-1];
        d[0]=v;
    }
};
template<class D> inline u32 reference(D &io,Positions &past,bool memo,u32 d=0) {
    const u32 k=d?past.find(d):8;
    if(memo && io.bit(4096,k<8)) {
        const u32 j=number(io,0,k);
        require(j<8 && past.d[j]!=0);
        d=past.d[j];
    } else {
        const u32 trailing=number(io,1,d?std::countr_zero(d):0);
        require(trailing<=18);
        const u32 v=number(io,2+std::min(trailing,4u),d>>(trailing+1));
        require(v<(frameBits>>(trailing+1)));
        d=((2*v)+1)<<trailing;
    }
    if(memo) past.move(d);
    return d;
}
template<class D> inline Step answer(D &io,Answers &book,bool memo,Step s={}) {
    const u32 cached=memo?book.index(s):8;
    if(memo && io.bit(4097,cached<8)) {
        const u32 j=number(io,7,cached);
        require(j<book.size);
        s=book.items[j];
    } else {
        const u32 hasA=io.bit(4098,s.a!=0);
        const u32 hasB=!hasA || io.bit(4099,s.b!=0);
        const u32 same=hasA && hasB && io.bit(4100,s.a==s.b);
        if(hasA) s.a=1+number(io,8+hasB+same,s.a?s.a-1:0);
        if(hasB) s.b=same?s.a:1+number(io,11+hasA,s.b?s.b-1:0);
        const u32 kind=hasA?(hasB?2+same:0):1;
        s.same=number(io,13+kind,s.same);
        require(s.legal());
    }
    if(memo) book.learn(s);
    return s;
}
} // namespace g4
