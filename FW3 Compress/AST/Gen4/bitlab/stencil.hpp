#pragma once
#include "corridor.hpp"
#if defined(__AVX2__) && !defined(__CUDACC__) && !defined(G4_REFERENCE)
#include <immintrin.h>
#endif
namespace g4 {
// A simultaneous removal and insertion may return the two cursors to the
// same relative position. Infer the subset of coordinates that remain
// predictable across cycles, even when no full word can be copied.
inline u64 thinBits(u64 value,u64 keep) {
#if defined(__AVX2__) && !defined(__CUDACC__) && !defined(G4_REFERENCE)
    return _pext_u64(value,keep);
#else
    u64 bits=0;
    for(u32 k=0;keep;++k) {
        bits|=u64((value&keep&(~keep+1))!=0)<<k;keep&=keep-1;
    }
    return bits;
#endif
}
inline u64 fillBits(u64 value,u64 keep) {
#if defined(__AVX2__) && !defined(__CUDACC__) && !defined(G4_REFERENCE)
    return _pdep_u64(value,keep);
#else
    u64 result=0;
    while(keep) {
        if(value&1) result|=keep&(~keep+1);
        value>>=1;keep&=keep-1;
    }
    return result;
#endif
}
struct Stencil {
    u32 p=0,d=0,w=0,n=0;
    u64 known=0,invert=0;
    bool valid(u32 size) const {
        return w && w<=64 && w<=d && d<=p && p<=size && n && n<=size-p && !(n%w) &&
               known && !(known&~lo(w)) && !(invert&~known);
    }
};
inline Stencil discoverStencil(const Tape &x,const Corridor &v) {
    if(v.count<6 || v.change>192) return {};
    // Majority vote on the transfer distance, independent of the period.
    u32 d=0,votes=0;
    for(u32 k=0;k<v.count;++k) {
        const auto a=v.lag[k];
        if(!votes) {d=a;votes=1;}
        else if(d==a) ++votes;
        else --votes;
    }
    if(!votes || d<2) return {};
    const u32 middle=(v.first+v.count/2)*1024;
    if(middle<d+1024 || middle+2048>x.n) return {};
    const u32 origin=middle-1024;
    auto delta=[&](u32 p){return x.at(p)^x.at(p-d);};
    Stencil best;
    u32 gain=0;
    for(u32 w=1;w<=std::min(d,64u);++w) {
        const u64 mask=lo(w),pattern=delta(origin)&mask;
        u64 fixed=mask;
        for(u32 j=1;j<48 && fixed;++j) fixed&=~(delta(origin+j*w)^pattern);
        if(!fixed || u32(std::popcount(fixed))*1024<=gain*w) continue;
        u32 a=origin,b=origin+48*w;
        while(a>=d+w && !((delta(a-w)^pattern)&fixed)) a-=w;
        while(b+w<=x.n && !((delta(b)^pattern)&fixed)) b+=w;
        const u32 length=b-a;
        if(length<v.count*512) continue;
        const u32 value=u32((u64(std::popcount(fixed))*length*1024)/(u64(w)*x.n));
        if(value>gain) {
            best={a,d,w,length,fixed,pattern&fixed};
            gain=value;
        }
    }
    return best;
}
inline Tape applyStencil(const Tape &x,Stencil s) {
    require(s.valid(x.n));
    Tape b(x.n);
    b.put(s.p,19);b.put(s.d,19);b.put(s.n-1,19);b.put(s.w-1,6);
    b.put(s.known,s.w);b.put(s.invert,s.w);
    b.append(x,0,s.p);
    const u64 keep=lo(s.w)^s.known;
    const u32 width=std::popcount(keep);
    for(u32 p=s.p;p<s.p+s.n;p+=s.w) b.put(thinBits(x.at(p),keep),width);
    b.append(x,s.p+s.n,x.n-s.p-s.n);return b;
}
inline Tape undoStencil(const Envelope &e) {
    Reader r{e.body};
    Stencil s;
    s.p=r.get(19);s.d=r.get(19);s.n=r.get(19)+1;s.w=r.get(6)+1;
    const auto wide=[&](u32 n) {
        require(n<=64 && n<=e.body.n-r.p);
        const auto v=e.body.at(r.p)&lo(n);r.p+=n;return v;
    };
    s.known=wide(s.w);s.invert=wide(s.w);
    require(s.valid(e.n));
    Tape x(e.n);r.emit(x,s.p);
    const auto keep=lo(s.w)^s.known;
    const u32 width=std::popcount(keep);
    for(u32 p=s.p;p<s.p+s.n;p+=s.w) {
        const auto ref=(x.at(p-s.d)&s.known)^s.invert;
        x.put(ref|fillBits(wide(width),keep),s.w);
    }
    r.emit(x,e.n-x.n);require(r.p==e.body.n);
    return x;
}
}
