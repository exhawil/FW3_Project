#pragma once
// One synchronous block. Set only after all alternate search exits.
// On non-private frames the stock repcodes must remain untouched.
namespace joined {
extern "C" __declspec(thread) unsigned duoMode;
static thread_local const SeqStore_t* source;
#ifdef LINK_AUDIT
static thread_local U64 counts[16];
#ifdef LINK_SLOT
extern "C" size_t tapeCount(const SeqStore_t*);
static thread_local size_t observed;
static thread_local U64 volume[4];
extern "C" __declspec(dllexport) void linkVolume(U64* out){
    for(unsigned i=0;i<4;++i){out[i]=volume[i];volume[i]=0;}
}
#endif
extern "C" __declspec(dllexport) void linkCounts(U64* out){
    for(unsigned i=0;i<16;++i){out[i]=counts[i];counts[i]=0;}
}
extern "C" void linkOutcome(const SeqStore_t* s,size_t bytes){
    U32 i=bytes>1?8:bytes?10:12;
    ++counts[i];
#ifdef LINK_SLOT
    counts[i+1]+=observed;observed=0;
#else
    counts[i+1]+=s->sequences-s->sequencesStart;
#endif
    source=nullptr;
}
inline void record(const SeqStore_t* s,unsigned mode){
    ++counts[mode==262?0:mode==285?1:mode==290?2:3];
#ifdef LINK_SLOT
    observed=tapeCount(s);
    counts[4]+=observed;
    counts[5]+=s->sequences-s->sequencesStart;
#else
    counts[4]+=s->sequences-s->sequencesStart;
    counts[5]+=s->longLengthType!=ZSTD_llt_none;
#endif
}
#endif
inline bool startDirect(const SeqStore_t* s){
    source=duoMode==4?s:nullptr;
    return source!=nullptr;
}
extern "C" bool consumeDirect(const SeqStore_t* s){
    bool ok=source==s;source=nullptr;
#ifdef LINK_AUDIT
    ++counts[ok?6:14];
#ifdef LINK_SLOT
    counts[ok?7:15]+=tapeCount(s);
    auto bytes=s->lit-s->litStart;
    unsigned idx=bytes>=2048?0:2;
    ++volume[idx];volume[idx+1]+=bytes;
#else
    counts[ok?7:15]+=s->sequences-s->sequencesStart;
#endif
#endif
    return ok;
}
}
