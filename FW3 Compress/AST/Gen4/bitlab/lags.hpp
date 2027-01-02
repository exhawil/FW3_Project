#pragma once
#include "bits.hpp"
namespace g4 {
constexpr u32 shortLags=2048, longLags=512, lagCount=shortLags+longLags;
constexpr u32 lagWords=128, lagSlices=8;
struct Lag {u32 distance; float gain;};
constexpr u32 topLags=16;
struct Lags {Lag list[topLags];};
#if defined(__CUDACC__)
#define G4_LAG __host__ __device__ __forceinline__
#else
#define G4_LAG inline
#endif
G4_LAG u32 distanceAt(u32 k) {
    if(k<shortLags) return k+1;
    const u32 j=k-shortLags;
    // Seek the next four octaves, using equally spaced candidates within each octave.
    return (129+(j&127))<<(4+(j>>7));
}
G4_LAG u32 sampleAt(u32 n,u32 i) {
    constexpr u32 reserve=65536;
    const u32 span=(n-reserve)/lagSlices;
    return reserve+(i/(lagWords/lagSlices))*span+64*(i%(lagWords/lagSlices));
}
#undef G4_LAG
struct LagTimes {double up=0,kernel=0,down=0;};
#if defined(G4_GPU)
void lagStart(u32 cap);
void lagRank(std::span<const Tape> x,Lags *out,LagTimes &ms);
void lagStop();
#endif
} // namespace g4
