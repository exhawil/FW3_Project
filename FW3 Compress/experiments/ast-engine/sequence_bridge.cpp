// Part of the pinned static Zstd build. Keep internal declarations out of AST.
// The storage belongs to this call; Zstd may split and mutate raw sequences.
#define ZSTD_DISABLE_DEPRECATE_WARNINGS
extern "C" {
#include "compress/zstd_compress_internal.h"
}
#include "../ast-contract/recipe.hpp"

namespace fw3::ast::engine::detail {
size_t compressGaps(ZSTD_CCtx* context,void* dst,size_t capacity,const void* src,size_t size,
                    const Repeat* repeats,size_t count) noexcept {
    // Engine::encode checked every range and its bytes before this call.
    // Preserve the active profile, including the small-input table sizes.
    auto reset=ZSTD_CCtx_reset(context,ZSTD_reset_session_only);
    if(ZSTD_isError(reset))return reset;
    ZSTD_parameters params{};
    params.cParams=ZSTD_getCParamsFromCCtxParams(&context->requestedParams,size,0,ZSTD_cpm_noAttachDict);
    params.cParams.windowLog=20;
    params.fParams.contentSizeFlag=1;
    auto status=ZSTD_compressBegin_advanced(context,nullptr,0,params,size);
    if(ZSTD_isError(status))return status;
    rawSeq seq[repeatLimit];
    unsigned cursor=0;
    for(size_t i=0;i<count;++i) {
        auto r=repeats[i];
        seq[i]={r.destination-r.source,r.destination-cursor,r.length};
        cursor=r.destination+r.length;
    }
    ZSTD_referenceExternalSequences(context,seq,count);
    auto result=ZSTD_compressEnd(context,dst,capacity,src,size);
    // Drop all references before returning, including on destination errors.
    context->externSeqStore=kNullRawSeqStore;
    ZSTD_CCtx_reset(context,ZSTD_reset_session_only);
    return result;
}
}
