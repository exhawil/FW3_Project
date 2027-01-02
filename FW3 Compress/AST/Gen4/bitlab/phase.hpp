#pragma once
#include "clock.hpp"
#include <cmath>

namespace g4 {
constexpr u32 probBits=11, scale=1u<<probBits, floorState=1u<<16, digit=15;
// For a 31-bit numerator the rounded-up multiplier has an error < 1/f.
// Division by 1 is the only case that needs a 33-bit multiplier.
struct Reciprocal {u64 factor;u32 shift;};
inline constexpr auto reciprocals=[] {
    std::array<Reciprocal,scale> a{};
    for(u32 i=1;i<scale;++i) {
        const u32 s=31+std::max(1u,u32(std::bit_width(i-1)));
        a[i]={((1ull<<s)+i-1)/i,s};
    }
    return a;
}();
inline u32 quotient(u32 n,u32 divisor) {
#if defined(G4_RECIP)
    const auto &q=reciprocals[divisor];
    return u32((q.factor*n)>>q.shift);
#else
    return n/divisor;
#endif
}
constexpr u32 ctxCap=4096;
struct Model {
    Rule rule;
    u32 order=0;
    bool valid() const {return rule.valid() && order<=12 && (rule.period<<order)<=ctxCap;}
    u32 size() const {return rule.period<<order;}
    bool operator==(const Model&) const=default;
};
struct Table {
    Model m;
    u16 f0[ctxCap];
};
struct Walk {
    u32 hist=0,phase=0;
    u32 key(const Model &m) const {return (phase<<m.order)+(hist>>(12-m.order));}
    void accept(const Model &m,u32 bit) {
        hist=(hist>>1)|(bit<<11);
        phase=m.rule.next(phase,hist>>8);
    }
};
struct Counts {u32 n=0,zero=0;};
inline u32 freq(Counts a) {
    return a.n?std::clamp(u32((u64(a.zero)*scale+a.n/2)/a.n),1u,scale-1):scale/2;
}
inline void writeModel(Tape &dst,const Table &t) {
    const auto &r=t.m.rule;
    dst.put(r.period-1,6);dst.put(t.m.order,4);
    dst.put(r.tag!=0,1);
    if(r.tag) {dst.put(r.tag,5);dst.put(r.extra-1,6);}
    for(u32 i=0;i<t.m.size();++i) dst.put(t.f0[i],probBits);
}
inline void readModel(Reader &r,Table &table) {
    auto &m=table.m;
    m.rule.period=r.get(6)+1;
    m.order=r.get(4);
    if(r.get(1)) {
        m.rule.tag=r.get(5);
        m.rule.extra=r.get(6)+1;
        require(m.rule.tag!=0);
    }
    require(m.valid());
    for(u32 i=0;i<m.size();++i) {
        table.f0[i]=u16(r.get(probBits));
        require(table.f0[i]!=0);
    }
}
struct WriterANS {
    u32 x=floorState;
    Tape stack;
    explicit WriterANS(u32 n):stack(n){}
    void push(u32 bit,u32 f0) {
        const u32 f=bit?scale-f0:f0;
        if(x>=f*((floorState>>probBits)<<digit)) {
            stack.put(x,digit);
            x>>=digit;
        }
        x+=quotient(x,f)*(scale-f)+(bit?f0:0);
    }
    void finish(Tape &out) const {
        out.put(x,31);
        for(u32 p=stack.n;p;p-=digit) out.put(stack.at(p-digit),digit);
    }
};
struct ReaderANS {
    u32 x;
    explicit ReaderANS(Reader &r):x(r.get(31)) {require(x>=floorState);}
    u32 pop(u32 f0,Reader &r) {
#if defined(G4_REFERENCE)
        const u32 v=x%scale;
        const bool one=v>=f0;
        const u32 start=one?f0:0,span=one?scale-f0:f0;
        x=(x/scale)*span+v-start;
        if(x<floorState) x=x*(1u<<digit)+r.get(digit);
        return u32(one);
#else
        const u32 low=x&(scale-1),bit=low>=f0;
        x=(x>>probBits)*(bit?scale-f0:f0)+(low-(bit?f0:0));
        if(x<floorState) x=(x<<digit)|r.get(digit);
        return bit;
#endif
    }
    void finish(const Reader &r) const {require(x==floorState && r.p==r.t.n);}
};

struct Fit {
    std::vector<u16> idx;
    Table table;
    u32 added=0;
    double bits=0;
};
// Construct the phase path once. The inserted bits are implicit in the rule.
// This intentionally simple reference keeps the path for reverse coding.
inline void fit(const Tape &x,Model m,Fit &f) {
    require(m.valid());
    f.table.m=m;
    f.idx.resize(x.n);
    std::array<Counts,ctxCap> count{};
    Walk w;
    f.added=0;
    for(u32 i=0;i<x.n;++i) {
        const u32 b=u32(x.w[i>>6]>>(i&63))&1;
        const u32 key=w.key(m);
        f.idx[i]=u16(key);
        ++count[key].n;count[key].zero+=1-b;
        const auto prev=w.phase;
        w.accept(m,b);
        f.added+=m.rule.inserts(prev,w.hist>>8);
    }
    f.bits=11+11*(m.rule.tag!=0)+probBits*m.size()+31;
    for(u32 j=0;j<m.size();++j) {
        const Counts a=count[j];
        const u32 f0=freq(a);
        f.table.f0[j]=u16(f0);
        if(a.n) f.bits+=double(a.n)*probBits-a.zero*std::log2(f0)-(a.n-a.zero)*std::log2(scale-f0);
    }
}
inline Tape encodePhase(const Tape &x,const Fit &f) {
    require(x.n==f.idx.size());
    Tape dst(x.n);
    writeModel(dst,f.table);
    WriterANS ans(x.n);
    for(u32 i=x.n;i>0;) {
        --i;
        const u32 b=u32(x.w[i>>6]>>(i&63))&1;
        ans.push(b,f.table.f0[f.idx[i]]);
    }
    ans.finish(dst);
    return dst;
}
inline Tape decodePhase(const Envelope &e) {
    Reader r{e.body};
    Table table;
    readModel(r,table);
    ReaderANS ans(r);
    Tape out(e.n);
    Walk w;
    for(u32 j=0;j<wordCount(e.n);++j) {
        u64 v=0;
        const u32 len=std::min(64u,e.n-64*j);
        for(u32 k=0;k<len;++k) {
            const u32 b=ans.pop(table.f0[w.key(table.m)],r);
            v|=u64(b)<<k;
            w.accept(table.m,b);
        }
        out.w[j]=v;
    }
    out.n=e.n;
    ans.finish(r);
    return out;
}
} // namespace g4
