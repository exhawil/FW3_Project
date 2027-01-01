#pragma once
// The encoded odd byte is the context for the *following* even byte.
// Preserve it across vectors, including when input and output alias.
static inline __m256i lookup16(__m256i keys,const Byte* table){
    auto lo=_mm256_i32gather_epi32((const int*)table,_mm256_and_si256(keys,_mm256_set1_epi32(65535)),1);
    auto hi=_mm256_i32gather_epi32((const int*)table,_mm256_srli_epi32(keys,16),1);
    return _mm256_and_si256(_mm256_blend_epi16(lo,_mm256_slli_epi32(hi,16),0xaa),_mm256_set1_epi16(255));
}
static void together(Byte* out,const Byte* src,size_t n){
    auto prev=_mm256_setzero_si256();
    size_t i=0;
    for(;i+32<=n;i+=32){
        auto x=_mm256_loadu_si256((const __m256i*)(src+i));
        auto left=_mm256_permute2x128_si256(prev,x,0x21);
        auto keys=_mm256_alignr_epi8(x,left,15);
        auto even=lookup16(keys,backMap);
        if(!i)even=_mm256_blendv_epi8(even,x,_mm256_set_epi64x(0,0,0,255));
        auto second=_mm256_or_si256(even,_mm256_and_si256(x,_mm256_set1_epi16(-256)));
        auto odd=lookup16(second,mapB);
        _mm256_storeu_si256((__m256i*)(out+i),_mm256_or_si256(even,_mm256_slli_epi16(odd,8)));
        prev=x;
    }
    unsigned context=unsigned(_mm256_extract_epi8(prev,31));
    for(;i<n;i+=2){
        Byte x=i?backMap[context+256u*src[i]]:src[i];
        out[i]=x;
        if(i+1<n){context=src[i+1];out[i+1]=mapB[x+256u*context];}
    }
}
// Work on bounded pieces. The byte just before a piece has been overwritten
// by the preceding piece, so carry the original odd byte in a register.
template<size_t span> static void tiled(Byte* out,const Byte* src,size_t n){
    static_assert(span%2==0);
    Byte carry=0;
    for(size_t i=0;i<n;i+=span){
        const size_t len=std::min(n-i,span);
        auto last=src[i+len-1];
        out[i]=i?backMap[carry+256u*src[i]]:src[i];
        applyPairs(out+i+1,src+i+1,len-1,backMap);
        applyPairs(out+i,out+i,len,mapB);
        carry=last;
    }
}
static void checkKernels(){
    verifyLift();
    // Negative parse tests intentionally leave incomplete tables.
    layers=2;
    for(unsigned j=0;j<65536;++j){
        mapB[j]=Byte((j>>8)^j);backMap[j]=Byte((j>>8)^j^57u);
    }
    Bytes src(maxLit+64),gold(maxLit+64),copy(maxLit+64);
    auto p=(Byte*)src.data(),q=(Byte*)gold.data(),r=(Byte*)copy.data();
    uint32_t state=37;
    for(auto& x:src){state=state*1664525+1013904223;x=char(state>>24);}
    for(auto kernel:{together,tiled<1024>,tiled<8192>}){
        for(size_t j=0;j<300;++j){
            auto n=j<260?j:maxLit-(j-260);
            for(auto off:{0,1,15}){
                const auto* original=undo(p+off,n,nullptr,0);
                std::memcpy(q,original,n);
                for(bool alias:{true,false}){
                    std::memcpy(r,p,src.size());
                    kernel(r+off,alias?r+off:p+off,n);
                    check(!std::memcmp(q,r+off,n));
                    check(!std::memcmp(r,p,off) && !std::memcmp(r+off+n,p+off+n,src.size()-off-n));
                }
            }
        }
    }
}
