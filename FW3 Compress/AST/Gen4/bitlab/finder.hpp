#pragma once
#include "bits.hpp"

namespace g4 {
constexpr u32 dictBits=16, dictSize=1u<<dictBits, words=frameBits/64;
struct Index {
    u32 first[dictSize];
    u64 match[words];
};
#if defined(__CUDACC__)
#define G4_HD __host__ __device__ __forceinline__
#else
#define G4_HD inline
#endif
// Evaluate a content trigger for 64 overlapping bit positions in parallel.
// The trigger looks only inside the 32-bit seed; no modulus on the position.
G4_HD u64 slide(u64 x,u64 y,u32 r) {return (x>>r)|(y<<(64-r));}
G4_HD u64 triggers(u64 x,u64 y) {
    const u64 a=x^slide(x,y,13);
    const u64 b=slide(x,y,3)^slide(x,y,19);
    const u64 c=slide(x,y,5)^slide(x,y,23);
    const u64 d=slide(x,y,11)^slide(x,y,29);
    return a & ~b & ~c & d;
}
G4_HD u32 slot(u32 x) {return (x*0x9e3779b1u)>>(32-dictBits);}
G4_HD u32 seed(u64 x,u64 y,u32 s) {return u32(s?slide(x,y,s):x);}
#undef G4_HD
inline void cpuIndex(const Tape &t,Index &ix) {
    std::memset(ix.first,0xff,sizeof(ix.first));
    std::memset(ix.match,0,sizeof(ix.match));
    for(u32 k=0;k<words && 64*k+32<=t.n;++k) {
        const u64 x=t.w[k],y=t.w[k+1];
        u64 mask=triggers(x,y)&lo(std::min(64u,t.n-31-64*k));
        while(mask) {
            const u32 j=std::countr_zero(mask),p=k*64+j;
            const u32 val=seed(x,y,j);
            u32 &a=ix.first[slot(val)];
            if(a==~0u) a=p;
            else if(u32(t.at(a))==val) ix.match[k]|=1ull<<j;
            mask&=mask-1;
        }
    }
}
struct GpuTimes { double upload=0,search=0,download=0; };
#if defined(G4_GPU)
void gpuStart(u32 capacity);
void gpuIndex(std::span<const Tape> frames,Index *dst,GpuTimes &times);
void gpuStop();
#endif
} // namespace g4
