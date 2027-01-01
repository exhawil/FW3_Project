// Internal ABI from the pinned Zstd revision. This unit uses baseline ISA.
#include "avx_support.hpp"
extern "C" {
#include "zstd_decompress_block.h"
decltype(ZSTD_decompressBlock_internal) ast_avx_ZSTD_decompressBlock_internal;
}

extern "C" size_t ast_dispatch_block(ZSTD_DCtx* ctx,void* out,size_t capacity,
                                    const void* src,size_t size,streaming_operation mode) {
    static const auto decode=fw3::ast::engine::detail::supportsSequenceISA()?ast_avx_ZSTD_decompressBlock_internal:ZSTD_decompressBlock_internal;
    return decode(ctx,out,capacity,src,size,mode);
}

