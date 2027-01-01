namespace lanes {
constexpr size_t tile=8192;
inline U pick(const B* p,U arm){
    U best=0,score=0;
    for(U d:{1,2,3,4,6,8,12,16}){
        U good=0,same=0;
        for(U j=0;j<8;++j){
            auto q=p+j*(tile/8)+64;
            auto a=_mm256_loadu_si256((const __m256i*)q);
            auto b=_mm256_loadu_si256((const __m256i*)(q-4*d));
            auto diff=_mm256_sub_epi32(a,b);
            auto closeMask=_mm256_cmpgt_epi32(_mm256_set1_epi32(32768),_mm256_abs_epi32(diff));
            good+=std::popcount(U(_mm256_movemask_ps(_mm256_castsi256_ps(closeMask))));
            same+=std::popcount(U(_mm256_movemask_ps(_mm256_castsi256_ps(_mm256_cmpeq_epi32(a,b)))));
        }
        auto s=good*2-same;
        if(s>score){score=s;best=d;}
    }
    U gate=arm>=5?48:76;
    if(score<gate)return 0;
    switch((arm-1)%4){
    case 0:return 1;
    case 1:return 2;
    case 2:return best+1;
    default:return best+33;
    }
}
inline void fold(const B* p,B* out,U code){
    constexpr U n=tile/4;
    U d=code>32?code-33:code-1;
    for(U i=0;i<n;++i){
        U v=load(p+i*4);
        if(d && i>=d)v-=load(p+4*(i-d));
        if(code>32)v=(v<<1)^U(0-(v>>31));
        out[i]=B(v);out[i+n]=B(v>>8);out[i+n*2]=B(v>>16);out[i+n*3]=B(v>>24);
    }
}
inline void undo(B* dst,U code){
    need((code>=1 && code<=17)||(code>=34 && code<=49));
    constexpr U n=tile/4;
    U d=code>32?code-33:code-1;
    alignas(32) B src[tile];std::memcpy(src,dst,tile);
    for(U i=0;i<n;++i){
        U v=U(src[i])|(U(src[i+n])<<8)|(U(src[i+n*2])<<16)|(U(src[i+n*3])<<24);
        if(code>32)v=(v>>1)^U(0-(v&1));
        if(d && i>=d)v+=load(dst+4*(i-d));
        put(dst+4*i,v);
    }
}
}
