#pragma once
#include "finder.hpp"

namespace g4 {
constexpr u32 marks=frameBits/32;
struct Hits {u32 v[marks];};
struct Policy {u32 width=32,level=3,hole=0;};
struct Scout {
    u32 capacity=0;
    void *packed=nullptr,*input=nullptr,*tables=nullptr,*output=nullptr,*delivery=nullptr;
    void *clock[4]{};
#if defined(G4_PIPE)
    void *other=nullptr;
#endif
#if defined(G4_GPU)
    explicit Scout(u32 n);
    ~Scout();
    void release() noexcept;
    Scout(const Scout&)=delete;
    const Hits *run(std::span<const Tape> x,Policy rule,GpuTimes &tm);
#endif
};
constexpr u32 slotCount=1u<<18;
#if defined(__CUDACC__)
#define G4_SCOUT __host__ __device__ __forceinline__
#else
#define G4_SCOUT inline
#endif
// 32 consecutive bit offsets share a 64-bit register. Each seed can hide
// an interior region, whose two lengths need not agree after matching.
G4_SCOUT u32 trigger(u64 word,u32 level) {
    const u32 a=u32(word^(word>>7));
    const u32 b=u32((word>>3)^(word>>9));
    const u32 c=u32((word>>1)^(word>>10));
    const u32 d=u32((word>>4)^(word>>11));
    return level==4?u32(triggers(word,0)):level==3?a&~b&~c:level==2?a&~b:level==1?a:~0u;
}
G4_SCOUT u32 seedKey(u64 word,Policy rule) {
    if(rule.hole) {
        const u32 left=rule.width/2;
        const u64 m=(1ull<<left)-1;
        word=(word&m)|((word>>rule.hole)&~m);
    }
    return u32(word&((1ull<<rule.width)-1));
}
G4_SCOUT u32 bucket(u32 key) {return (key*0x9e3779b1u)>>14;}
#undef G4_SCOUT
inline u32 hitPos(u32 j,u32 mark) {return j*32+(mark>>20);}
inline u32 hitSrc(u32 mark) {return (mark&0xfffff)-1;}
} // namespace g4
