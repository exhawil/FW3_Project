#include "internal.hpp"
#include <zstd.h>
#include <lz4.h>
#include <new>
#include <zstd_errors.h>
#define XXH_INLINE_ALL
#include <xxhash.h>
#include <algorithm>
#include <cstring>
#include <functional>

#if defined(FW3_XXH_AVX2) && defined(_MSC_VER)
#include <intrin.h>
#endif
namespace fw3::ast::engine {
#ifdef FW3_XXH_AVX2
std::uint64_t hash256(const void*,std::size_t,std::uint64_t) noexcept;
#endif
namespace {
using Size=std::size_t;
using U=std::uint64_t;
constexpr Byte magic[]{'A','S','T',1};
void put(Byte* p, U value, unsigned count) noexcept {
    for (unsigned k=0;k<count;++k) p[k]=Byte(value>>(8*k));
}
U get(const Byte* p, unsigned count) noexcept {
    U value=0;
    for (unsigned k=0;k<count;++k) value|=U(p[k])<<(8*k);
    return value;
}
bool overlap(Input a, Output b) noexcept {
    std::less<const Byte*> less;
    return !a.empty() && !b.empty() && less(a.data(),b.data()+b.size())
        && less(b.data(),a.data()+a.size());
}
#ifdef FW3_XXH_AVX2
bool supportsAVX2() noexcept {
#ifdef _MSC_VER
    int r[4];
    __cpuid(r,0);
    if(r[0]<7)return false;
    __cpuidex(r,1,0);
    constexpr int required=(1<<27)|(1<<28);
    if((r[2]&required)!=required || (_xgetbv(0)&6)!=6)return false;
    __cpuidex(r,7,0);
    return (r[1]&(1<<5))!=0;
#else
    return __builtin_cpu_supports("avx2");
#endif
}
#endif
U checksum(Input b,U seed=0) noexcept {
#ifdef FW3_XXH_AVX2
    if(b.size()>=1024) {
        static const bool enabled=supportsAVX2();
        if(enabled)return hash256(b.data(),b.size(),seed);
    }
#endif
    return XXH3_64bits_withSeed(b.data(),b.size(),seed);
}
U frameTag(Input frame) noexcept {
    // Cover the method, declared size, content checksum and entire payload.
    return checksum(frame.subspan(header),checksum(frame.first(16)));
}
} // namespace

struct Engine::State {
    std::unique_ptr<detail::Table> positions;
    std::unique_ptr<LZ4_stream_t> lz4;
    ZSTD_CCtx* encoder=nullptr;
    Recipe configured=Recipe::store;
    ZSTD_DCtx* decoder=nullptr;
    ~State() {
        ZSTD_freeCCtx(encoder);
        ZSTD_freeDCtx(decoder);
    }
};

std::uint64_t Engine::digest(Input bytes) noexcept {return checksum(bytes);}

Engine::Engine() : state(new State) {}
Engine::~Engine() = default;

Result Engine::encode(Recipe recipe, Input src, Output dst) noexcept {
    if (src.size()>limit) return {Error::too_large};
    if (dst.size()<src.size()+header) return {Error::buffer};
    if (overlap(src,dst)) return {Error::overlap};
    if (Byte(recipe)>Byte(Recipe::sparse_search)) return {Error::invalid};

    // Cap payload at the source size. An expansion is represented literally,
    // never by trying a second compressor or guessing a different recipe.
    Output payload=dst.subspan(header,src.size());
    Method method=Method::store;
    Size n=0;
    if (!src.empty() && recipe==Recipe::match) {
        if (!state->positions) state->positions.reset(new(std::nothrow) detail::Table);
        if (!state->positions) return {Error::codec};
        n=detail::pack(src,payload,*state->positions);
        method=Method::match;
    } else if (!src.empty() && recipe==Recipe::lz4) {
        if (!state->lz4) state->lz4.reset(new(std::nothrow) LZ4_stream_t);
        if (!state->lz4) return {Error::codec};
        n=Size(LZ4_compress_fast_extState(state->lz4.get(),
            reinterpret_cast<const char*>(src.data()),reinterpret_cast<char*>(payload.data()),
            int(src.size()),int(payload.size()),1));
        method=Method::lz4;
    } else if (!src.empty() && recipe!=Recipe::store) {
        if (!state->encoder) state->encoder=ZSTD_createCCtx();
        if (!state->encoder) return {Error::codec};
        auto* c=state->encoder;
        if(state->configured!=recipe) {
            state->configured=Recipe::store;
            // Reset sticky parameters when the planner switches between profiles.
            if (ZSTD_isError(ZSTD_CCtx_reset(c,ZSTD_reset_session_and_parameters)))
                return {Error::codec};
            auto set=[&](ZSTD_cParameter key,int value) {
                return !ZSTD_isError(ZSTD_CCtx_setParameter(c,key,value));
            };
            if (!set(ZSTD_c_compressionLevel,recipe==Recipe::entropy ? 3 : 1))
                return {Error::codec};
            if (recipe==Recipe::fast_code || recipe==Recipe::sparse_search) {
                // The sparse profile skips more candidates but keeps short
                // matches in repeated headers. No format detection here.
                const bool sparse=recipe==Recipe::sparse_search;
                if (!set(ZSTD_c_strategy,ZSTD_fast) ||
                    !set(ZSTD_c_minMatch,sparse ? 4 : 5) ||
                    !set(ZSTD_c_hashLog,sparse ? 13 : 14) ||
                    !set(ZSTD_c_targetLength,sparse ? 2 : 0))return {Error::codec};
            } else if (recipe==Recipe::balanced || recipe==Recipe::compact) {
                if (!set(ZSTD_c_strategy,ZSTD_dfast) ||
                    !set(ZSTD_c_minMatch,recipe==Recipe::compact ? 6 : 5) ||
                    !set(ZSTD_c_hashLog,recipe==Recipe::balanced ? 17 : 15) ||
                    !set(ZSTD_c_chainLog,13))return {Error::codec};
            }
            state->configured=recipe;
        }
        n=ZSTD_compress2(c,payload.data(),payload.size(),src.data(),src.size());
        if (ZSTD_isError(n)) {
            if (ZSTD_getErrorCode(n)!=ZSTD_error_dstSize_tooSmall) return {Error::codec};
            n=0;
        }
        method=Method::zstd;
    }
    const U digest=checksum(src);
    if (!n || n>=src.size()) {
        method=Method::store;
        n=src.size();
        if (n) std::memcpy(payload.data(),src.data(),n);
    }
    std::copy_n(magic,4,dst.data());
    dst[4]=Byte(method);
    put(dst.data()+5,src.size(),3);
    put(dst.data()+8,digest,8);
    put(dst.data()+16,frameTag(dst.first(header+n)),8);
    return {Error::none,header+n,method,digest};
}

Result Engine::decode(Input frame, Output dst) noexcept {
    if (frame.size()<header || frame.size()>header+limit ||
        std::memcmp(frame.data(),magic,4)!=0 || frame[4]>Byte(Method::lz4))
        return {Error::invalid};
    const Size n=Size(get(frame.data()+5,3));
    const auto method=Method(frame[4]);
    const Input payload=frame.subspan(header);
    if (n>limit || (method==Method::store ? payload.size()!=n :
        payload.empty() || payload.size()>=n)) return {Error::invalid};
    if (dst.size()<n) return {Error::buffer};
    dst=dst.first(n);
    if (overlap(frame,dst)) return {Error::overlap};
    if (frameTag(frame)!=get(frame.data()+16,8)) return {Error::checksum};
    switch (method) {
    case Method::store:
        if (n) std::memcpy(dst.data(),payload.data(),n);
        break;
    case Method::match:
        if (!detail::unpack(payload,dst)) return {Error::invalid};
        break;
    case Method::lz4:
        if (LZ4_decompress_safe(reinterpret_cast<const char*>(payload.data()),
            reinterpret_cast<char*>(dst.data()),int(payload.size()),int(n))!=int(n))
            return {Error::invalid};
        break;
    case Method::zstd:
        if (ZSTD_getFrameContentSize(payload.data(),payload.size())!=n ||
            ZSTD_findFrameCompressedSize(payload.data(),payload.size())!=payload.size())
            return {Error::invalid};
        if (!state->decoder) state->decoder=ZSTD_createDCtx();
        if (!state->decoder) return {Error::codec};
        if (ZSTD_decompressDCtx(state->decoder,dst.data(),n,payload.data(),payload.size())!=n)
            return {Error::invalid};
        break;
    }
    const auto digest=checksum(dst);
    if (digest!=get(frame.data()+8,8)) return {Error::checksum};
    return {Error::none,n,method,digest};
}
} // namespace fw3::ast::engine
