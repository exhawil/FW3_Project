// This translation unit must not be built with /arch:AVX2.
#include "avx_support.hpp"
extern "C" {
#include "compress/zstd_compress_sequences.h"
#include "common/huf.h"
decltype(HUF_compress4X_usingCTable) ast_literal_bits;
decltype(ZSTD_encodeSequences) ast_dispatch_sequences;
decltype(ZSTD_encodeSequences) ast_bitstream;
int ast_vector_codes(const SeqStore_t*);
}

extern "C" int ast_dispatch_codes(const SeqStore_t* s) {
    static const bool enabled=fw3::ast::engine::detail::supportsSequenceISA();
    if(enabled && s->sequences-s->sequencesStart>=64)return ast_vector_codes(s);
    return ZSTD_seqToCodes(s);
}

extern "C" size_t ast_dispatch_sequences(void* dst,size_t cap,const FSE_CTable* mt,const BYTE* mc,
        const FSE_CTable* ot,const BYTE* oc,const FSE_CTable* lt,const BYTE* lc,
        const SeqDef* seq,size_t n,int longOffsets,int bmi2) {
    static const bool enabled=fw3::ast::engine::detail::supportsSequenceISA();
    const auto write=enabled && !longOffsets && n && cap>8 ? ast_bitstream : ZSTD_encodeSequences;
    return write(dst,cap,mt,mc,ot,oc,lt,lc,seq,n,longOffsets,bmi2);
}

extern "C" size_t ast_dispatch_literals(void* dst,size_t cap,const void* src,size_t n,
                                         const HUF_CElt* table,int flags) {
    static const bool enabled=fw3::ast::engine::detail::supportsSequenceISA();
    const auto write=enabled && n>=1024 && n<=131072 ? ast_literal_bits : HUF_compress4X_usingCTable;
    return write(dst,cap,src,n,table,flags);
}
