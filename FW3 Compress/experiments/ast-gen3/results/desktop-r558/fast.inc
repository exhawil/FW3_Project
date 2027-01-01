namespace lanes {
constexpr size_t tile=8192;
template<U d> inline U score(const B* p){
    auto nearCount=_mm256_setzero_si256();
    for(U j=0;j<4;++j){
        auto q=p+j*(tile/4)+64;
        auto a=_mm256_loadu_si256((const __m256i*)q);
        auto b=_mm256_loadu_si256((const __m256i*)(q-4*d));
        auto diff=_mm256_sub_epi32(a,b);
        auto lo=_mm256_srai_epi32(_mm256_slli_epi32(diff,16),16);
        auto keep=_mm256_cmpeq_epi32(diff,lo);
        auto zero=_mm256_cmpeq_epi32(diff,_mm256_setzero_si256());
        nearCount=_mm256_add_epi32(nearCount,_mm256_sub_epi32(zero,_mm256_add_epi32(keep,keep)));
    }
    auto x=_mm_add_epi32(_mm256_castsi256_si128(nearCount),_mm256_extracti128_si256(nearCount,1));
    x=_mm_add_epi32(x,_mm_srli_si128(x,8));
    return U(_mm_cvtsi128_si32(_mm_add_epi32(x,_mm_srli_si128(x,4))));
}
inline U pick(const B* p,U arm){
    U best=0,top=0;
    auto test=[&]<U d>(){
        auto s=score<d>(p);
        if(s>top){top=s;best=d;}
    };
    test.template operator()<1>();test.template operator()<2>();
    test.template operator()<3>();test.template operator()<4>();
    test.template operator()<8>();
    constexpr U levels[]={0,38,42,46,50,54,58,62,46,46};
    return top>=levels[arm]?best+33:0;
}
inline __m128i get(const B* p){return _mm_loadu_si128((const __m128i*)p);}
inline void set(B* p,__m128i v){_mm_storeu_si128((__m128i*)p,v);}
inline void fold(const B* p,B* out,U code){
    constexpr U n=tile/4;U step=(code-33)*4;
    alignas(32) B first[32]{};
    std::memcpy(first,p,step);
    auto delta=[&](U i){
        auto a=get(p+i);
        auto prev=i>=step?get(p+i-step):_mm_setzero_si128();
        if(i<step && i+16>step){
            std::memcpy(first+step-i,p,i+16-step);
            std::memset(first,0,step-i);
            prev=get(first);
        }
        auto v=_mm_sub_epi32(a,prev);
        return _mm_xor_si128(_mm_slli_epi32(v,1),_mm_srai_epi32(v,31));
    };
    auto bytes=[](__m128i v){return _mm_shuffle_epi8(v,_mm_setr_epi8(0,4,8,12,1,5,9,13,2,6,10,14,3,7,11,15));};
    for(U j=0;j<tile;j+=64){
        auto a=bytes(delta(j)),b=bytes(delta(j+16)),c=bytes(delta(j+32)),d=bytes(delta(j+48));
        auto ab=_mm_unpacklo_epi32(a,b),cd=_mm_unpacklo_epi32(c,d);
        auto hi=_mm_unpackhi_epi32(a,b),lo=_mm_unpackhi_epi32(c,d);
        set(out+j/4,_mm_unpacklo_epi64(ab,cd));
        set(out+j/4+n,_mm_unpackhi_epi64(ab,cd));
        set(out+j/4+2*n,_mm_unpacklo_epi64(hi,lo));
        set(out+j/4+3*n,_mm_unpackhi_epi64(hi,lo));
    }
}
inline void undo(B* dst,U code){
    need(code>=34 && code<=41);
    constexpr U n=tile/4;U step=(code-33)*4;
    alignas(32) B data[tile+32]{};
    B* tmp=data+32;
    auto write=[&](U i,__m128i v){
        auto z=_mm_xor_si128(_mm_srli_epi32(v,1),_mm_sub_epi32(_mm_setzero_si128(),_mm_and_si128(v,_mm_set1_epi32(1))));
        set(tmp+i,z);
    };
    for(U j=0;j<n;j+=16){
        auto a=get(dst+j),b=get(dst+j+n),c=get(dst+j+n*2),d=get(dst+j+n*3);
        auto ab=_mm_unpacklo_epi8(a,b),cd=_mm_unpacklo_epi8(c,d);
        auto hi=_mm_unpackhi_epi8(a,b),lo=_mm_unpackhi_epi8(c,d);
        write(j*4,_mm_unpacklo_epi16(ab,cd));
        write(j*4+16,_mm_unpackhi_epi16(ab,cd));
        write(j*4+32,_mm_unpacklo_epi16(hi,lo));
        write(j*4+48,_mm_unpackhi_epi16(hi,lo));
    }
    auto prefix=[&]<U k>(){
        auto last=_mm_setzero_si128();
        for(U j=0;j<tile;j+=16){
            auto v=get(tmp+j);
            if constexpr(k==1){
                v=_mm_add_epi32(v,_mm_slli_si128(v,4));
                v=_mm_add_epi32(v,_mm_slli_si128(v,8));
                v=_mm_add_epi32(v,_mm_shuffle_epi32(last,255));
            }else if constexpr(k==2){
                v=_mm_add_epi32(v,_mm_slli_si128(v,8));
                v=_mm_add_epi32(v,_mm_shuffle_epi32(last,238));
            }else if constexpr(k==4)v=_mm_add_epi32(v,last);
            set(dst+j,v);last=v;
        }
    };
    if(step==4)prefix.template operator()<1>();
    else if(step==8)prefix.template operator()<2>();
    else if(step==16)prefix.template operator()<4>();
    else {
        std::memcpy(dst,tmp,step);
        for(U j=step;j<tile;j+=4)put(dst+j,load(tmp+j)+load(dst+j-step));
    }
}
}
