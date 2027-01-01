#pragma once
// AVX2/BMI comparison kernels for a local x64 experiment. Only the later
// pointer needs a bound because the source is an earlier span in the prefix.
namespace orbit {
static __forceinline __m256i equal32(const BYTE* a,const BYTE* b){
    const auto x=_mm256_loadu_si256(reinterpret_cast<const __m256i*>(a));
    const auto y=_mm256_loadu_si256(reinterpret_cast<const __m256i*>(b));
    return _mm256_cmpeq_epi8(x,y);
}
static __declspec(noinline) size_t lastBytes(const BYTE* p,const BYTE* q,const BYTE* end){
    return fw3::ast::engine::detail::countRemainder(p,q,end);
}
template<bool pair>
static __forceinline size_t extendAll(const BYTE* p,const BYTE* q,const BYTE* end){
    const auto begin=p;
    if constexpr(pair){
        while(end-p>=64){
            auto a=equal32(p,q),b=equal32(p+32,q+32);
            if(_mm256_movemask_epi8(_mm256_and_si256(a,b))!=-1){
                U64 lanes=U32(_mm256_movemask_epi8(a))|(U64(U32(_mm256_movemask_epi8(b)))<<32);
                return size_t(p-begin)+std::countr_zero(~lanes);
            }
            p+=64;q+=64;
        }
    }
    while(end-p>=32){
        auto mask=~U32(_mm256_movemask_epi8(equal32(p,q)));
        if(mask)return size_t(p-begin)+std::countr_zero(mask);
        p+=32;q+=32;
    }
    return size_t(p-begin)+lastBytes(p,q,end);
}
template<bool pair>
static __declspec(noinline) size_t extendMore(const BYTE* p,const BYTE* q,const BYTE* end){
    return extendAll<pair>(p,q,end);
}
template<unsigned mode>
static __forceinline size_t measureRun(const BYTE* p,const BYTE* q,const BYTE* end){
    if constexpr(mode==13 || mode==14){
        if(end-p<32)return lastBytes(p,q,end);
        auto mask=~U32(_mm256_movemask_epi8(equal32(p,q)));
        if(mask)return std::countr_zero(mask);
        return 32+extendMore<mode==14>(p+32,q+32,end);
    }else if constexpr(mode==15 || mode==16){
        return extendAll<mode==16>(p,q,end);
    }else if constexpr(mode==17 || mode==18){
        return extendMore<mode==18>(p,q,end);
    }else if constexpr(mode==19 || mode==20){
        if(end-p<64)return extendAll<false>(p,q,end);
        const U32 low=U32(_mm256_movemask_epi8(equal32(p,q)));
        const U32 high=U32(_mm256_movemask_epi8(equal32(p+32,q+32)));
        U64 missing=~(low|(U64(high)<<32));
        if(missing)return std::countr_zero(missing);
        return 64+extendMore<mode==20>(p+64,q+64,end);
    }else return fw3::ast::engine::detail::prefixLength(p,q,end);
}
}
