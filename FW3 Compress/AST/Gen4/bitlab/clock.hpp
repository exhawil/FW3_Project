#pragma once
#include "bits.hpp"

namespace g4 {
// An event adds replicas of the bit just consumed. No position list is transmitted.
// tag == 0 means the unaltered clock. Otherwise its highest bit indicates
// pattern length. The most recent bit is the high pattern bit.
struct Rule {
    u32 period=1,tag=0,extra=0;
    bool valid() const {
        return period>=1 && period<=64 && (tag==0?extra==0:
               tag>=2 && tag<32 && period>1 && extra>0 && extra<=period);
    }
    u32 event(u32 hist) const {
        if(!tag) return 0;
        const u32 k=std::bit_width(tag)-1;
        return ((hist&15)>>(4-k))==(tag^(1u<<k));
    }
    u32 next(u32 phase,u32 hist) const {
        const u32 next=phase+1+inserts(phase,hist);
        return next>=period?next-period:next;
    }
    u32 inserts(u32 phase,u32 hist) const {
        return (extra==period?period-1-phase:extra)*event(hist);
    }
    bool operator==(const Rule&) const =default;
};
constexpr u32 ranks=4;
struct Guess { Rule r;float score; };
struct Ranking {Guess pace[ranks],extend[ranks];};
struct ScanMs {double up=0,kernel=0,down=0;};
#if defined(G4_GPU)
void clockStart(u32 frames);
void clockRank(std::span<const Tape> x, Ranking *out, ScanMs &ms);
void clockStop();
#endif
inline u32 pushHist(u32 hist,u32 b) {return (hist>>1)|(b<<3);}
struct PhaseClock {
    u32 phase=0,hist=0;
    void consume(const Rule &r,u32 b) {
        hist=pushHist(hist,b);
        phase=r.next(phase,hist);
    }
};
} // namespace g4
