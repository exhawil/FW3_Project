// Included inside namespace phrases. Each 8-bit mask describes eight input
// lanes. Two entropy streams carry masks and the remaining bytes.
struct Shuffle {
    alignas(16) Byte keep[16],scatter[16],pivot[16];
    unsigned kept;
};
static constexpr auto patterns=[]{
    std::array<Shuffle,256> result{};
    for(unsigned mask=0;mask<256;++mask){
        auto& t=result[mask];
        for(auto& x:t.keep)x=128;
        for(auto& x:t.scatter)x=128;
        for(unsigned i=0;i<8;++i){
            if(mask&(1u<<i))t.pivot[i]=255;
            else{t.keep[t.kept]=Byte(i);t.scatter[i]=Byte(t.kept++);}
        }
    }
    return result;
}();
struct Planes {Byte flags[max/8+32],values[max+32];};
static thread_local Planes planes;
static Byte common(const Byte* src,size_t n){
    unsigned freq[256]={};
    for(size_t j=0;j<8;++j)for(size_t i=0;i<64;++i)++freq[src[j*(n-64)/7+i]];
    return Byte(std::max_element(freq,freq+256)-freq);
}
static size_t split(const Byte* src,size_t n,Byte pivot){
    size_t i=0,k=0;
#if defined(__AVX2__) || defined(_M_AVX2)
    auto value=_mm_set1_epi8(char(pivot));
    for(;i+16<=n;i+=16){
        auto a=_mm_loadu_si128((const __m128i*)(src+i));
        unsigned mask=_mm_movemask_epi8(_mm_cmpeq_epi8(a,value));
        auto& lo=patterns[mask&255];
        auto& hi=patterns[mask>>8];
        planes.flags[i/8]=Byte(mask);planes.flags[i/8+1]=Byte(mask>>8);
        auto x=_mm_shuffle_epi8(a,_mm_load_si128((const __m128i*)lo.keep));
        auto y=_mm_shuffle_epi8(_mm_srli_si128(a,8),_mm_load_si128((const __m128i*)hi.keep));
        _mm_storel_epi64((__m128i*)(planes.values+k),x);
        _mm_storel_epi64((__m128i*)(planes.values+k+lo.kept),y);
        k+=lo.kept+hi.kept;
    }
#endif
    for(;i<n;++i){
        if(i%8==0)planes.flags[i/8]=0;
        if(src[i]==pivot)planes.flags[i/8]|=Byte(1u<<(i%8));
        else planes.values[k++]=src[i];
    }
    return k;
}
static size_t join(Byte* dst,size_t n,Byte pivot){
    size_t i=0,k=0;
#if defined(__AVX2__) || defined(_M_AVX2)
    auto value=_mm_set1_epi8(char(pivot));
    auto merge=[&](const Shuffle& t,const Byte* p){
        auto a=_mm_loadl_epi64((const __m128i*)p);
        return _mm_or_si128(_mm_shuffle_epi8(a,_mm_load_si128((const __m128i*)t.scatter)),
                            _mm_and_si128(value,_mm_load_si128((const __m128i*)t.pivot)));
    };
    for(;i+16<=n;i+=16){
        const auto& lo=patterns[planes.flags[i/8]];
        const auto& hi=patterns[planes.flags[i/8+1]];
        auto a=merge(lo,planes.values+k),b=merge(hi,planes.values+k+lo.kept);
        _mm_storeu_si128((__m128i*)(dst+i),_mm_unpacklo_epi64(a,b));
        k+=lo.kept+hi.kept;
    }
#endif
    for(;i<n;++i)dst[i]=(planes.flags[i/8]&(1u<<(i%8)))?pivot:planes.values[k++];
    return k;
}
static size_t storePlane(Byte* dst,size_t cap,const Byte* src,size_t n){
    if(!n)return 0;
    HUF_repeat rep=HUF_repeat_none;
    size_t c=n<32?0:HUF_compress4X_repeat(dst,cap,src,n,255,11,w.memory,sizeof(w.memory),w.ct,&rep,0);
    if(c==1 && cap)dst[0]=src[0];
    if(c && !HUF_isError(c) && c<n)return c;
    if(n>cap)return size_t(-1);
    std::memcpy(dst,src,n);return n;
}
static bool loadPlane(Byte* dst,size_t n,const Byte* src,size_t c){
    if(c==n){if(n)std::memcpy(dst,src,n);return true;}
    if(c>n || !c)return false;
    if(c==1){std::memset(dst,*src,n);return true;}
    return HUF_decompress4X_hufOnly_wksp(w.dt,dst,n,src,c,w.memory,sizeof(w.memory),0)==n;
}
static size_t bitmap(Byte* b,size_t cap,const Byte* src,size_t n,unsigned m){
    if(cap<=header+1)return 0;
    Byte pivot=m==15?0:common(src,n);
    size_t k=split(src,n,pivot);
    size_t masks=(n+7)/8;
    auto dst=b+header+1;
    auto space=cap-header-1;
    auto a=storePlane(dst,space,planes.flags,masks);
    if(a>=space)return 0;
    auto c=storePlane(dst+a,space-a,planes.values,k);
    if(c>space-a || header+1+a+c>=n)return 0;
    put(b,2);b[3]=Byte(m);put(b+4,n);put(b+7,a);put(b+10,c+a+1);b[header]=pivot;
    return header+1+a+c;
}
static bool unbitmap(const Byte* p,size_t n,size_t a,size_t c){
    size_t masks=(n+7)/8;
    if(!a || a>=c || !loadPlane(planes.flags,masks,p+1,a))return false;
    if(n%8 && planes.flags[masks-1]>>(n%8))return false;
    size_t count=0;
    for(size_t i=0;i<masks;++i)count+=std::popcount(planes.flags[i]);
    if(count>n || !loadPlane(planes.values,n-count,p+1+a,c-1-a))return false;
    if(join(w.literals.data(),n,p[0])!=n-count)return false;
    ++w.stats.sections;w.stats.bytes+=n;w.stats.transformed+=n-count+masks;
    w.stats.refs+=masks;w.stats.copied+=count;
    return true;
}
