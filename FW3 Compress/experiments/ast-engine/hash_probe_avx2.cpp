// Research only. Compile separately so the benchmark can check the ISA first.
#include <cstdint>
#include <cstddef>
#define XXH_INLINE_ALL
#include <xxhash.h>

namespace {
template<size_t ahead>
std::uint64_t probe(const void* p,size_t n,std::uint64_t seed) noexcept {
    constexpr size_t stride=XXH_SECRET_CONSUME_RATE;
    constexpr size_t line=XXH_STRIPE_LEN;
    constexpr size_t keyEnd=XXH_SECRET_DEFAULT_SIZE-line;
    constexpr size_t group=(keyEnd/stride)*line;
    static_assert(line==64 && group==1024 && ahead>=group);
    if(n<65536)return XXH3_64bits_withSeed(p,n,seed);
    alignas(64) xxh_u8 custom[XXH_SECRET_DEFAULT_SIZE];
    if(seed)XXH3_initCustomSecret(custom,seed);
    const auto* key=seed?custom:XXH3_kSecret;
    alignas(64) xxh_u64 acc[XXH_ACC_NB]=XXH3_INIT_ACC;
    auto* ptr=static_cast<const xxh_u8*>(p);
    size_t left=n;
    // Issue one hint per two stripes, always within the current input.
    while(left>=ahead+group) {
        for(size_t i=0;i<group/line;i+=2) {
            _mm_prefetch(reinterpret_cast<const char*>(ptr+i*line+ahead),_MM_HINT_T0);
            XXH3_accumulate_512(acc,ptr+i*line,key+i*stride);
            XXH3_accumulate_512(acc,ptr+(i+1)*line,key+(i+1)*stride);
        }
        XXH3_scrambleAcc(acc,key+keyEnd);
        left-=group;
        ptr+=group;
    }
    // Use the standard final-stripe handling with the original total length.
    XXH3_hashLong_internal_loop(acc,ptr,left,key,XXH_SECRET_DEFAULT_SIZE,XXH3_accumulate,XXH3_scrambleAcc);
    return XXH3_finalizeLong_64b(acc,key,n);
}
}
std::uint64_t hashProbe(const void* p,size_t n,std::uint64_t seed,unsigned distance) noexcept {
    switch(distance) {
    case 1024:return probe<1024>(p,n,seed);
    case 2048:return probe<2048>(p,n,seed);
    case 4096:return probe<4096>(p,n,seed);
    default:return XXH3_64bits_withSeed(p,n,seed);
    }
}
