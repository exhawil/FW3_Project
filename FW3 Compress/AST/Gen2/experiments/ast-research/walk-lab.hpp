#pragma once
// Internal to namespace slots. One-shot 4 MiB bench only.
#include "prefix-audit.hpp"
namespace walk {
#ifdef WALK_FIXED
static constexpr unsigned method=WALK_FIXED;
#else
static thread_local unsigned method;
#endif
struct Stats{
    U64 probes,misses,repeats,left,right,chain,tagChecks,sourceChecks,
        oldNear,oldFar,repeatShort,directShort,emptyRuns,back,chainShort,alias,stale,notOlder;
};
static thread_local Stats events[2];
#ifndef WALK_FIXED
extern "C" __declspec(dllexport) void setWalk(unsigned id){
    method=id;
    if(id==629)prefixAudit::state.begin();
    if(id==604){events[0]={};events[1]={};}
}
extern "C" __declspec(dllexport) size_t walkStats(U64* p,size_t n){
    if(n!=sizeof(events))return 0;
    ZSTD_memcpy(p,events,n);return n;
}
#endif
// Start slightly inside a verified prefix. The main pair loop guarantees
// 12 bytes at its probe. No overread at the right edge of the source.
template<unsigned skip>
static inline size_t finish(const BYTE* p,U32 d,const BYTE* end){
    const auto diff=MEM_readLE64(p+skip)^MEM_readLE64(p+skip-d);
    if(diff)return skip+std::countr_zero(diff)/8;
    return skip+8+ZSTD_count(p+skip+8,p+skip+8-d,end);
}
}
