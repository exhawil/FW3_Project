// Build three separate objects. The linker's direct definitions replace
// only the corresponding static library members. Do not ship the probes.
#include <cstddef>
extern "C" void account(unsigned,size_t,size_t,size_t);
#if defined(LITERALS)
#define ast_literal_bits actual_bits
#include "../ast-engine/literal_bits.cpp"
#undef ast_literal_bits
extern "C" size_t ast_literal_bits(void* dst,size_t cap,const void* src,size_t n,const HUF_CElt* table,int flags){
    auto used=actual_bits(dst,cap,src,n,table,flags);
    account(used?3:4,n,0,used);
    return used;
}
#else
#if defined(PAIRED)
#define ast_prefix_pair actual_prefix_pair
#include "../ast-engine/prefix_pair.cpp"
#undef ast_prefix_pair
#define ENTRY ast_prefix_pair
#define ACTUAL actual_prefix_pair
#else
#define ast_compact_prefix actual_prefix_compact
#define ACTUAL actual_prefix_compact
#include "../ast-engine/compact_prefix.cpp"
#undef ast_compact_prefix
#define ENTRY ast_compact_prefix
#ifdef ORBIT_COVER
#include "orbit.hpp"
#endif
#endif
extern "C" size_t ENTRY(ZSTD_MatchState_t* ms,SeqStore_t* seq,U32* rep,const void* src,size_t n){
    unsigned route=2;
#if defined(PAIRED)
    if(fw3::ast::engine::detail::pairedProfile(ms->cParams,n)){
        auto start=static_cast<const BYTE*>(src);
        auto low=ZSTD_getLowestPrefixIndex(ms,U32(start+n-ms->window.base),ms->cParams.windowLog);
        if(low<=U32(start-ms->window.base))route=0;
    }
#else
    if(fw3::ast::engine::detail::compactProfile(ms->cParams,n))route=1;
#endif
    auto lit=seq->lit;
    auto first=seq->sequences;
#if defined(ORBIT_COVER) && defined(COMPACT)
    const auto selected=orbit::eligible(ms,src,n);
    if(selected)route=ms->cParams.hashLog==15?3:4;
    auto tail=selected?orbit::run(ms,seq,rep,src,n):ACTUAL(ms,seq,rep,src,n);
#else
    auto tail=ACTUAL(ms,seq,rep,src,n);
#endif
    account(route,n,n-tail-size_t(seq->lit-lit),size_t(seq->sequences-first));
    return tail;
}
#endif
