// Only the ordinary x64 no-dictionary dispatch table calls this specialization.
extern "C" {
#include "compress/zstd_double_fast.h"
}
#include "prefix_profile.hpp"
#ifndef AST_COMPACT_SIMD_COUNT
#define AST_COMPACT_COUNT ZSTD_count
#else
#include "compact_count.hpp"
#define AST_COMPACT_COUNT fw3::ast::engine::detail::prefixLength
#endif
#include "compact_body.inc"
#undef AST_COMPACT_COUNT

extern "C" size_t ast_compact_prefix(ZSTD_MatchState_t* ms,SeqStore_t* seq,U32* rep,
                                     const void* src,size_t n) {
    if(!fw3::ast::engine::detail::compactProfile(ms->cParams,n))
        return ZSTD_compressBlock_doubleFast(ms,seq,rep,src,n);
    return ZSTD_compressBlock_doubleFast_noDict_generic(ms,seq,rep,src,n,6);
}
