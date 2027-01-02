#pragma once
#include "outside.hpp"
#include "fields.hpp"
namespace g4 {
// The same answers that relate adjacent bits can relate dictionary locations.
// Predict the next location by advancing both sides, then code the signed gap.
struct Cursor {u32 end=0;Address source=0;u32 prev=0;};
template<class D> inline Strip entry(D &io,Cursor &c,Strip v={}) {
    const u32 gap=number(io,0,v.pos-c.end);
    require(gap<=frameBits);
    const u32 pos=c.end+gap;
    require(c.source<=extMask-gap);
    const Address prediction=c.source+gap;
    const bool negative=v.source<prediction;
    const Address distance=negative?prediction-v.source:v.source-prediction;
    Address q=0;
    const bool near=io.bit(4100+c.prev,distance<65536)!=0;
    if(near) {
        const u32 mag=number(io,1,u32(distance));
        require(mag<65536);
        const bool backward=mag && io.bit(4102,negative);
        require(backward?mag<=prediction:mag<=extMask-prediction);
        q=backward?prediction-mag:prediction+mag;
        require(q<=extMask);
    } else {
        const bool same=io.bit(4103,v.source/frameBits==c.source/frameBits)!=0;
        if(same) q=(c.source/frameBits)*frameBits;
        else for(u32 i=19;i<extBits;++i) q|=Address(io.bit(4120+i,u32((v.source>>i)&1)))<<i;
        for(u32 i=0;i<19;++i) q|=io.bit(4120+i,(v.source>>i)&1)<<i;
    }
    const u32 len=95+1+number(io,2+near,v.len>=96?v.len-96:0);
    require(pos+len<=frameBits && q<=extMask-len);
    c={pos+len,q+len,u32(near)};
    return {pos,q,len};
}
inline Tape writeLedger(std::span<const Strip> v) {
    Decisions io;
    Cursor c;
    for(auto s:v) entry(io,c,s);
    Tape dst;
    io.finish(dst);
    return dst;
}
inline std::vector<Strip> readLedger(Reader &r,u32 count) {
    const u32 n=r.get(20);
    require(n<=r.t.n-r.p);
    Tape description(n);
    r.emit(description,n);
    Reader q{description};Restore io(q);
    Cursor c;
    std::vector<Strip> strips(count);
    for(auto &v:strips) v=entry(io,c);
    io.ans.finish(q);
    return strips;
}
} // namespace g4
