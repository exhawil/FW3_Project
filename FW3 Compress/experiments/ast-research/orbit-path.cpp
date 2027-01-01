// Research-only link override of the selected Zstd block entry.
#include <chrono>
#include <cstdint>
#if defined(PAIRED)
#define ast_prefix_pair originalPaired
#include "../ast-engine/prefix_pair.cpp"
#undef ast_prefix_pair
#define ENTRY ast_prefix_pair
#define OLD originalPaired
#else
#define ast_compact_prefix originalCompact
#include "../ast-engine/compact_prefix.cpp"
#undef ast_compact_prefix
#define ENTRY ast_compact_prefix
#define OLD originalCompact
#endif
#ifdef ORBIT_TRACE
extern "C" void logOrbit(const unsigned long long*);
#endif
#if defined(ORBIT_TEST) && !defined(PAIRED)
#include "orbit.hpp"
#endif
extern "C" size_t ENTRY(ZSTD_MatchState_t* ms,SeqStore_t* seq,U32* rep,const void* src,size_t n){
#if defined(ORBIT_TEST) && !defined(PAIRED)
    const bool selected=orbit::eligible(ms,src,n);
#ifdef GAP_SURVEY
    gaplab::Trace trace(ms,seq,rep,src,n);
#endif
#endif
#ifdef ORBIT_TRACE
    unsigned route=2;
    auto& p=ms->cParams;
    auto base=ms->window.base;
    auto index=U32(static_cast<const BYTE*>(src)-base);
    auto low=ZSTD_getLowestPrefixIndex(ms,U32(index+n),p.windowLog);
#if defined(PAIRED)
    if(fw3::ast::engine::detail::pairedProfile(p,n) && low<=index)route=0;
#else
    route=fw3::ast::engine::detail::compactProfile(p,n)?1:3;
#endif
    auto lit=seq->lit;
    auto first=seq->sequences;
    U32 a=rep[0],b=rep[1],c=0;
    auto start=std::chrono::steady_clock::now();
#endif
    auto tail=
#if defined(ORBIT_TEST) && !defined(PAIRED)
        selected?orbit::run(ms,seq,rep,src,n):
#endif
        OLD(ms,seq,rep,src,n);
#if defined(GAP_SURVEY) && !defined(PAIRED)
    trace.finish(tail);
#endif
#ifdef ORBIT_TRACE
    auto ns=std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-start).count();
    unsigned long long v[25]={route,p.hashLog,p.chainLog,p.minMatch,p.windowLog,index,low,n,
        n-tail-size_t(seq->lit-lit),size_t(seq->sequences-first),size_t(ns)};
    for(auto it=first;it!=seq->sequences;++it){
        auto len=ZSTD_getSequenceLength(seq,it);
        auto l=len.litLength;
        v[11]+=l==0;v[12]+=l==1;v[13]+=l==2;
        v[14]+=it->offBase==1;
        v[15]+=len.matchLength<8;v[16]+=len.matchLength>=32;
        v[17]+=l==0 && it->offBase>3;
        if(it->offBase>3){
            auto off=it->offBase-3;
            v[18]+=off==a;v[19]+=off==b;v[20]+=off==c;
            v[21]+=off<256;v[22]+=off>=16384;
            v[23]+=off!=a && (off-a<=4 || a-off<=4);
            c=b;b=a;a=off;
        }else if(it->offBase==1 && !l){auto tmp=a;a=b;b=tmp;}
        else if(it->offBase!=1)++v[24];
    }
    logOrbit(v);
#endif
    return tail;
}
