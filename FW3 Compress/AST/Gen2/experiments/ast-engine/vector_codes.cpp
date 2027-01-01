#include <immintrin.h>
extern "C" {
#include "compress/zstd_compress_internal.h"
}
namespace {
using V=__m256i;
inline V splat(int x){return _mm256_set1_epi32(x);}
inline V add(V a,V b){return _mm256_add_epi32(a,b);}
inline V exponent(V x) {
    return _mm256_srli_epi32(_mm256_castps_si256(_mm256_cvtepi32_ps(x)),23);
}
inline V distance(V x) {
    // All AST frame distances are exact in single precision. In wider
    // windows shift only the large values, including those above INT_MAX.
    if(_mm256_testz_si256(x,splat(-16777216)))return add(exponent(x),splat(-127));
    V small=_mm256_cmpeq_epi32(_mm256_srli_epi32(x,24),splat(0));
    V shift=_mm256_andnot_si256(small,splat(8));
    return add(exponent(_mm256_srlv_epi32(x,shift)),add(shift,splat(-127)));
}
// Each 32-bit pair still contains the original two U16 lengths. Evaluate
// both lower envelopes together. The stride-16 ramp only applies to ML,
// so give LL an intercept above its maximum code. For zero, the biased
// exponent wraps to a large unsigned halfword and the identity ramp wins.
inline V lengths(V x) {
    auto ramp=[](V part,int ll,int ml) {
        return _mm256_add_epi16(part,splat(ll|(ml<<16)));
    };
    auto a=_mm256_min_epu16(x,ramp(_mm256_srli_epi16(x,1),8,16));
    auto b=_mm256_min_epu16(ramp(_mm256_srli_epi16(x,2),14,26),
                            ramp(_mm256_srli_epi16(x,3),18,32));
    auto c=ramp(_mm256_srli_epi16(x,4),64,36);
    auto ll=add(exponent(_mm256_and_si256(x,splat(65535))),splat(19-127));
    auto ml=add(exponent(_mm256_srli_epi32(x,16)),splat(36-127));
    auto tail=_mm256_blend_epi16(ll,_mm256_slli_epi32(ml,16),0xaa);
    return _mm256_min_epu16(_mm256_min_epu16(a,b),_mm256_min_epu16(c,tail));
}
template<int mask>
inline V fields(V a,V b) {
    return _mm256_castps_si256(_mm256_shuffle_ps(
        _mm256_castsi256_ps(a),_mm256_castsi256_ps(b),mask));
}
// A pair of length fields stays interleaved after narrowing. Below 256
// the last plateau of each code is determined by its upper nibble.
// Keep shifts within each byte even though AVX2 shifts 16-bit lanes.
inline V packedLengths(V x,V y) {
    if(!_mm256_testz_si256(_mm256_or_si256(x,y),_mm256_set1_epi16(-256)))
        return _mm256_packus_epi16(lengths(x),lengths(y));
    const V z=_mm256_packus_epi16(x,y);
    auto ramp=[](V part,int ll,int ml) {
        return _mm256_add_epi8(part,_mm256_set1_epi16(short(ll|(ml<<8))));
    };
    const V a=ramp(_mm256_and_si256(_mm256_srli_epi16(z,1),_mm256_set1_epi8(127)),8,16);
    const V b=ramp(_mm256_and_si256(_mm256_srli_epi16(z,2),_mm256_set1_epi8(63)),14,26);
    const V c=ramp(_mm256_and_si256(_mm256_srli_epi16(z,3),_mm256_set1_epi8(31)),18,32);
    const V index=_mm256_and_si256(_mm256_srli_epi16(z,4),_mm256_set1_epi8(15));
    const V ll=_mm256_shuffle_epi8(_mm256_broadcastsi128_si256(
        _mm_setr_epi8(24,24,24,24,25,25,25,25,26,26,26,26,26,26,26,26)),index);
    const V ml=_mm256_shuffle_epi8(_mm256_broadcastsi128_si256(
        _mm_setr_epi8(36,37,38,39,40,41,42,42,43,43,43,43,43,43,43,43)),index);
    const V tail=_mm256_blendv_epi8(ll,ml,_mm256_set1_epi16(-256));
    return _mm256_min_epu8(_mm256_min_epu8(_mm256_min_epu8(z,a),_mm256_min_epu8(b,c)),tail);
}
inline void convert(const SeqDef* p,BYTE* ll,BYTE* ml,BYTE* of) {
    const auto read=[&](size_t i){return _mm256_loadu_si256(reinterpret_cast<const V*>(p+i));};
    V a=read(0),b=read(4),c=read(8),d=read(12);
    // Packing is lane-local. Low lane holds pairs 0,4,8,12, high lane
    // holds 2,6,10,14. Interleave pairs only once at each final store.
    auto m=packedLengths(fields<0xdd>(a,b),fields<0xdd>(c,d));
    auto order=_mm256_setr_epi8(0,2,4,6,8,10,12,14,1,3,5,7,9,11,13,15,
                                0,2,4,6,8,10,12,14,1,3,5,7,9,11,13,15);
    auto t=_mm256_shuffle_epi8(m,order);
    auto lo=_mm256_castsi256_si128(t),hi=_mm256_extracti128_si256(t,1);
    _mm_storeu_si128(reinterpret_cast<__m128i*>(ll),_mm_unpacklo_epi16(lo,hi));
    _mm_storeu_si128(reinterpret_cast<__m128i*>(ml),_mm_unpackhi_epi16(lo,hi));
    auto f=_mm256_packus_epi32(distance(fields<0x88>(a,b)),distance(fields<0x88>(c,d)));
    auto v=_mm_packus_epi16(_mm256_castsi256_si128(f),_mm256_extracti128_si256(f,1));
    _mm_storeu_si128(reinterpret_cast<__m128i*>(of),_mm_unpacklo_epi16(v,_mm_srli_si128(v,8)));
}
}
extern "C" int ast_vector_codes(const SeqStore_t* s) {
    static_assert(sizeof(SeqDef)==8 && offsetof(SeqDef,offBase)==0 &&
                  offsetof(SeqDef,litLength)==4 && offsetof(SeqDef,mlBase)==6);
    auto p=s->sequencesStart;
    const auto n=size_t(s->sequences-p);
    size_t i=0;
    // Recompute a partial tail from the last 16 complete input records.
    // The code buffers are disjoint from the immutable sequences.
    if(n>=16)for(;i<n;i+=16) {
        const auto j=i>n-16?n-16:i;
        convert(p+j,s->llCode+j,s->mlCode+j,s->ofCode+j);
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
