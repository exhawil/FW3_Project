#pragma once
#include "compact.hpp"
namespace g4 {
struct Mirror {
    u32 width=0,offset=0;
    bool valid() const {return width>=2 && width<=64 && offset<width;}
};
struct ScanResult {
    Mirror turn{};
    int original=0,score=0;
};
#if defined(G4_GPU)
void scanMirrors(std::span<const Tape> inputs,ScanResult *out);
#endif
inline u64 reverseField(u64 x,u32 w) {
    constexpr u64 a=0x5555555555555555ull,b=0x3333333333333333ull,
                  c=0x0f0f0f0f0f0f0f0full,d=0x00ff00ff00ff00ffull,
                  e=0x0000ffff0000ffffull;
    x=((x>>1)&a)|((x&a)<<1);
    if(w<=2) return x;
    x=((x>>2)&b)|((x&b)<<2);
    if(w<=4) return x;
    x=((x>>4)&c)|((x&c)<<4);
    if(w<=8) return x;
    x=((x>>8)&d)|((x&d)<<8);
    if(w<=16) return x;
    x=((x>>16)&e)|((x&e)<<16);
    if(w<=32) return x;
    return (x>>32)|(x<<32);
}
inline Tape mirror(const Tape &x,Mirror m) {
    const u32 w=m.width,off=m.offset;
    require(m.valid() && off<=x.n);
    Tape out(x.n);out.append(x,0,off);
    if(std::has_single_bit(w)) {
        for(;out.n+64<=x.n;) out.put(reverseField(x.at(out.n),w),64);
        const u32 tail=(x.n-out.n)/w*w;
        if(tail) out.put(reverseField(x.at(out.n),w),tail);
    } else {
        for(;out.n+w<=x.n;) out.put(reverseField(x.at(out.n),64)>>(64-w),w);
    }
    out.append(x,out.n,x.n-out.n);
    return out;
}
inline Tape mirrorBody(const Tape &y,Mirror m,u32 id) {
    require(id<std::size(compactRules));
    Tape b(y.n);
    b.put(m.width-1,6);b.put(m.offset,6);b.put(id,4);
    Decisions io;io.events.reserve(y.n+256);
    parallelBits<4,true>(io,y,y.n,compactRules[id]);
    io.finish(b);return b;
}
inline Tape mirrorMesh(const Tape &x,Mirror m,u32 id) {
    return mirrorBody(mirror(x,m),m,id);
}
inline Tape turned(const Tape &x,Mirror m) {
    const auto y=mirror(x,m);
    const auto s=correlation(y);
    return mirrorBody(y,m,s>=64?10:s>=12?5:12);
}
inline Tape undoMirrorMesh(const Envelope &e) {
    Reader r{e.body};Tape y(e.n);
    const Mirror m{1+r.get(6),r.get(6)};
    const u32 id=r.get(4);
    require(m.valid() && m.offset<=e.n && id<std::size(compactRules));
    Restore io(r);
    parallelBits<4,false>(io,y,e.n,compactRules[id]);
    io.ans.finish(r);return mirror(y,m);
}
}
