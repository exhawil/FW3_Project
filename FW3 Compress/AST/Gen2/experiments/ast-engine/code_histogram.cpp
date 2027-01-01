// Only the pinned encoder's trusted LL, ML and offset code arrays use this
// entry point. Raw literals and checked input stay with the general histogram.
#include <emmintrin.h>
#include <cstdint>
#include <cstring>
extern "C" {
#include "compress/hist.h"
#include "compress/zstd_compress_internal.h"
decltype(HIST_countFast_wksp) ast_code_histogram;
}
static_assert(MaxLL<64 && MaxML<64 && MaxOff<64);

extern "C" size_t ast_code_histogram(unsigned* count,unsigned* maxSymbol,const void* src,
                                     size_t n,void* work,size_t capacity) {
    if(n<128 || n>65535 || *maxSymbol>=64)
        return HIST_countFast_wksp(count,maxSymbol,src,n,work,capacity);
    // Even the sum of all lanes fits in a U16. Use distinct rows so
    // runs of the same symbol don't serialize successive increments.
    alignas(64) U16 h[8][64]{};
    auto p=static_cast<const BYTE*>(src);
    for(;n>=8;n-=8,p+=8) {
        U32 a,b;
        std::memcpy(&a,p,4);
        std::memcpy(&b,p+4,4);
        ++h[0][BYTE(a)]; ++h[1][BYTE(a>>8)]; ++h[2][BYTE(a>>16)]; ++h[3][a>>24];
        ++h[4][BYTE(b)]; ++h[5][BYTE(b>>8)]; ++h[6][BYTE(b>>16)]; ++h[7][b>>24];
    }
    for(size_t i=0;i<n;++i)++h[i][p[i]];
    unsigned totals[64];
    auto peak=_mm_setzero_si128();
    for(unsigned j=0;j<64;j+=8) {
        auto load=[&](unsigned i) {
            return _mm_load_si128(reinterpret_cast<const __m128i*>(&h[i][j]));
        };
        auto sum=[&](unsigned i) {
            return _mm_add_epi16(_mm_add_epi16(load(i),load(i+1)),_mm_add_epi16(load(i+2),load(i+3)));
        };
        const auto x=_mm_add_epi16(sum(0),sum(4));
        _mm_storeu_si128(reinterpret_cast<__m128i*>(totals+j),_mm_unpacklo_epi16(x,_mm_setzero_si128()));
        _mm_storeu_si128(reinterpret_cast<__m128i*>(totals+j+4),_mm_unpackhi_epi16(x,_mm_setzero_si128()));
        peak=_mm_add_epi16(peak,_mm_subs_epu16(x,peak));
    }
    std::memcpy(count,totals,(*maxSymbol+1)*sizeof(unsigned));
    while(*maxSymbol && !count[*maxSymbol])--*maxSymbol;
    U16 maxima[8];
    _mm_storeu_si128(reinterpret_cast<__m128i*>(maxima),peak);
    unsigned largest=0;
    for(auto v:maxima)if(v>largest)largest=v;
    return largest;
}
