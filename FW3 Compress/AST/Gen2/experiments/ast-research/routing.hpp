#include "profile.hpp"
static size_t packProfile(ZSTD_CCtx* ctx,Input s,Output dst){
    const unsigned mode=selectProfile(s);
    dst[0]=Byte(mode);
    checked(ZSTD_CCtx_reset(ctx,ZSTD_reset_session_and_parameters));
    auto set=[&](ZSTD_cParameter key,int val){checked(ZSTD_CCtx_setParameter(ctx,key,val));};
    set(ZSTD_c_compressionLevel,1);
    if(mode!=1){
        set(ZSTD_c_windowLog,22);
        set(ZSTD_c_hashLog,mode==77?15:16);
        if(mode!=77){
            set(ZSTD_c_minMatch,7);
            set(ZSTD_c_targetLength,2);
            if(mode==74)set(ZSTD_c_literalCompressionMode,ZSTD_lcm_huffman);
        }
    }
    return 1+checked(ZSTD_compress2(ctx,dst.data()+1,dst.size()-1,s.data(),s.size()));
}
