// Internal ABI from the pinned Zstd revision. This unit uses baseline ISA.
#include <intrin.h>
extern "C" {
#include "zstd_decompress_block.h"
decltype(ZSTD_decompressBlock_internal) ast_avx_ZSTD_decompressBlock_internal;
}

static bool supported() noexcept {
    int r[4];
    __cpuid(r,0);
    if(r[0]<7)return false;
    __cpuidex(r,1,0);
    constexpr int state=(1<<27)|(1<<28);
    if((r[2]&state)!=state || (_xgetbv(0)&6)!=6)return false;
    __cpuidex(r,7,0);
    constexpr int features=(1<<3)|(1<<5)|(1<<8); // BMI1, AVX2, BMI2
    return (r[1]&features)==features;
}

extern "C" size_t ast_dispatch_block(ZSTD_DCtx* ctx,void* out,size_t capacity,
                                    const void* src,size_t size,streaming_operation mode) {
    static const auto decode=supported()?ast_avx_ZSTD_decompressBlock_internal:ZSTD_decompressBlock_internal;
    return decode(ctx,out,capacity,src,size,mode);
}

