#pragma once
#include <cstdint>
#include <cstring>
namespace matchlines {
// Separate diagnostic DLL only. Every candidate compares identical ranges.
// Count lines touched by a hypothetical first read. This is not a PMU.
using W=uint64_t;
struct Record {
    W calls,compared,full,crossSrc,crossDst,extraSrc,extraDst,extraBytes;
};
static_assert(sizeof(Record)==8*sizeof(W));
static thread_local Record stats[3][4][4];
extern "C" __declspec(dllexport) void matchLines(W* dst){
    std::memcpy(dst,stats,sizeof(stats));std::memset(stats,0,sizeof(stats));
}
inline void observe(unsigned policy,const unsigned char* a,unsigned distance,
                    const unsigned char* end,const unsigned char* stop){
    unsigned band=distance<=64?0:distance<=4096?1:distance<=65536?2:3;
    size_t available=end-a;
    size_t need=stop-a+(stop!=end);
    // Count only complete probes. When count==width the first probe
    // might be followed by further reads, not included in this model.
    for(unsigned j=0;j<4;++j){
        auto& t=stats[policy][band][j];
        unsigned width=8u<<j;
        ++t.calls;
        if(available<width)continue;
        ++t.compared;
        t.full+=size_t(stop-a)>=width;
        unsigned dstRoom=64-(uintptr_t(a)&63),srcRoom=64-(uintptr_t(a-distance)&63);
        t.crossDst+=dstRoom<width;t.crossSrc+=srcRoom<width;
        t.extraDst+=dstRoom<width && need<=dstRoom;
        t.extraSrc+=srcRoom<width && need<=srcRoom;
        if(need<width)t.extraBytes+=width-need;
    }
}
}
