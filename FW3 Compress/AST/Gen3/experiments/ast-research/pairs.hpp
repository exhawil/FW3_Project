// Pair nearby high bits so a byte-oriented Huffman table sees their
// correlation. No per-pair tags or context lookup on the decode path.
template<unsigned r,bool inverse>
static void transpose(Byte* dst,const Byte* src,size_t n){
    constexpr unsigned lo=(1u<<r)-1;
    constexpr unsigned hi=lo<<(8-r);
    size_t k=n/2,i=0;
#if defined(__AVX2__) || defined(_M_AVX2)
    const auto low=_mm256_set1_epi8(char(lo)),high=_mm256_set1_epi8(char(hi));
    for(;i+32<=k;i+=32){
        __m256i a,b;
        if constexpr(inverse){
            a=_mm256_loadu_si256((const __m256i*)(src+i));
            b=_mm256_loadu_si256((const __m256i*)(src+k+i));
        }else{
            const auto mask=_mm256_set1_epi16(255);
            auto x=_mm256_loadu_si256((const __m256i*)(src+2*i));
            auto y=_mm256_loadu_si256((const __m256i*)(src+2*i+32));
            a=_mm256_permute4x64_epi64(_mm256_packus_epi16(_mm256_and_si256(x,mask),_mm256_and_si256(y,mask)),0xd8);
            b=_mm256_permute4x64_epi64(_mm256_packus_epi16(_mm256_srli_epi16(x,8),_mm256_srli_epi16(y,8)),0xd8);
        }
        auto u=_mm256_or_si256(_mm256_andnot_si256(low,a),_mm256_and_si256(low,_mm256_srli_epi16(b,8-r)));
        auto v=_mm256_or_si256(_mm256_andnot_si256(high,b),_mm256_and_si256(high,_mm256_slli_epi16(a,8-r)));
        if constexpr(inverse){
            auto x=_mm256_unpacklo_epi8(u,v),y=_mm256_unpackhi_epi8(u,v);
            _mm256_storeu_si256((__m256i*)(dst+2*i),_mm256_permute2x128_si256(x,y,0x20));
            _mm256_storeu_si256((__m256i*)(dst+2*i+32),_mm256_permute2x128_si256(x,y,0x31));
        }else{
            _mm256_storeu_si256((__m256i*)(dst+i),u);
            _mm256_storeu_si256((__m256i*)(dst+k+i),v);
        }
    }
#endif
    for(;i<k;++i){
        unsigned a=src[inverse?i:2*i],b=src[inverse?k+i:2*i+1];
        dst[inverse?2*i:i]=Byte((a&~lo)|(b>>(8-r)));
        dst[inverse?2*i+1:k+i]=Byte((b&~hi)|(a<<(8-r)));
    }
    if(n%2)dst[n-1]=src[n-1];
}
template<bool inverse>
static void swapBits(unsigned m,Byte* dst,const Byte* src,size_t n){
    using Fn=void(*)(Byte*,const Byte*,size_t);
    constexpr Fn f[]={transpose<0,inverse>,transpose<1,inverse>,transpose<2,inverse>,
        transpose<3,inverse>,transpose<4,inverse>,transpose<5,inverse>,
        transpose<6,inverse>,transpose<7,inverse>};
    f[m-17](dst,src,n);
}
static size_t pairs(Byte* dst,size_t cap,const Byte* src,size_t n,unsigned m){
    swapBits<false>(m,w.buffer.data(),src,n);
    size_t k=n/2;
    size_t a=storePlane(dst+header,cap-header,w.buffer.data(),k);
    if(a>=cap-header)return 0;
    size_t b=storePlane(dst+header+a,cap-header-a,w.buffer.data()+k,n-k);
    if(b>cap-header-a || header+a+b>=n)return 0;
    put(dst,2);dst[3]=Byte(m);put(dst+4,n);put(dst+7,a);put(dst+10,a+b);
    return header+a+b;
}
static bool unpairs(const Byte* src,size_t n,size_t a,size_t c,unsigned m){
    size_t k=n/2;
    if(!a || a>=c || !loadPlane(w.buffer.data(),k,src,a) ||
       !loadPlane(w.buffer.data()+k,n-k,src+a,c-a))return false;
    swapBits<true>(m,w.literals.data(),w.buffer.data(),n);
    ++w.stats.sections;w.stats.bytes+=n;w.stats.transformed+=n;
    return true;
}
