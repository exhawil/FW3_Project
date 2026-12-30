#include <immintrin.h>
extern "C" {
#include "compress/zstd_compress_internal.h"
}
namespace {
using V=__m256i;
inline V splat(int x){return _mm256_set1_epi32(x);}
inline V add(V a,V b){return _mm256_add_epi32(a,b);}
inline V low(V a,V b){return _mm256_min_epu32(a,b);}
// Exact conversion for [1,2^24]. Shift larger offsets first so even
// 2^k-1 retains its exponent under every floating point rounding mode.
inline V exponent(V x) {
    return _mm256_srli_epi32(_mm256_castps_si256(_mm256_cvtepi32_ps(x)),23);
}
inline V distance(V x) {
    V shift=_mm256_and_si256(_mm256_cmpeq_epi32(_mm256_srli_epi32(x,24),splat(0)),splat(8));
    shift=_mm256_xor_si256(shift,splat(8));
    return add(exponent(_mm256_srlv_epi32(x,shift)),add(shift,splat(-127)));
}
// Both length alphabets are lower envelopes of piecewise linear ramps
// and a logarithmic tail. Clamping zero only affects the unused tail.
template<bool match> inline V length(V x) {
    V a=low(x,add(_mm256_srli_epi32(x,1),splat(match?16:8)));
    V b=low(add(_mm256_srli_epi32(x,2),splat(match?26:14)),
            add(_mm256_srli_epi32(x,3),splat(match?32:18)));
    V c=add(exponent(_mm256_max_epu32(x,splat(1))),splat((match?36:19)-127));
    if constexpr(match)c=low(c,add(_mm256_srli_epi32(x,4),splat(36)));
    return low(low(a,b),c);
}
inline void store(BYTE* out,V x) {
    auto v=_mm_packus_epi32(_mm256_castsi256_si128(x),_mm256_extracti128_si256(x,1));
    _mm_storel_epi64(reinterpret_cast<__m128i*>(out),_mm_packus_epi16(v,v));
}
}
extern "C" int ast_vector_codes(const SeqStore_t* s) {
    static_assert(sizeof(SeqDef)==8 && offsetof(SeqDef,offBase)==0 &&
                  offsetof(SeqDef,litLength)==4 && offsetof(SeqDef,mlBase)==6);
    auto p=s->sequencesStart;
    const auto n=size_t(s->sequences-p);
    size_t i=0;
    for(;i+8<=n;i+=8) {
        V a=_mm256_loadu_si256(reinterpret_cast<const V*>(p+i));
        V b=_mm256_loadu_si256(reinterpret_cast<const V*>(p+i+4));
        V order=_mm256_setr_epi32(0,1,4,5,2,3,6,7);
        V d=_mm256_permutevar8x32_epi32(_mm256_castps_si256(_mm256_shuffle_ps(
            _mm256_castsi256_ps(a),_mm256_castsi256_ps(b),0x88)),order);
        V l=_mm256_permutevar8x32_epi32(_mm256_castps_si256(_mm256_shuffle_ps(
            _mm256_castsi256_ps(a),_mm256_castsi256_ps(b),0xdd)),order);
        store(s->ofCode+i,distance(d));
        store(s->llCode+i,length<false>(_mm256_and_si256(l,splat(65535))));
        store(s->mlCode+i,length<true>(_mm256_srli_epi32(l,16)));
    }
    for(;i<n;++i) {
        s->llCode[i]=BYTE(ZSTD_LLcode(p[i].litLength));
        s->mlCode[i]=BYTE(ZSTD_MLcode(p[i].mlBase));
        s->ofCode[i]=BYTE(ZSTD_highbit32(p[i].offBase));
    }
    if(s->longLengthType==ZSTD_llt_literalLength)s->llCode[s->longLengthPos]=MaxLL;
    if(s->longLengthType==ZSTD_llt_matchLength)s->mlCode[s->longLengthPos]=MaxML;
    return 0;
}
