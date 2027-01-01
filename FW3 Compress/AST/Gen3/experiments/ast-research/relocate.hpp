template<bool inverse>
static inline void relocate(Byte* data,size_t i){
    if(Byte(data[i+3]+1)>1)return;
    uint32_t x;
    std::memcpy(&x,data+i,4);
    if constexpr(std::endian::native!=std::endian::little){
        x=0;
        for(unsigned j=0;j<4;++j)x|=uint32_t(data[i+j])<<(8*j);
    }
    // Arithmetic modulo 2^25. Expand the top bit to preserve the eligibility test.
    const auto base=uint32_t(i+4);
    x=inverse?x-base:x+base;
    x=(x&0xffffffu)|((0u-((x>>24)&1))<<24);
    if constexpr(std::endian::native==std::endian::little)std::memcpy(data+i,&x,4);
    else for(unsigned j=0;j<4;++j)data[i+j]=Byte(x>>(8*j));
}
template<bool inverse>
static void addresses(Output data,bool extended,size_t i=0){
    // Skip each recognized operand even if it fails the sign-extension test.
    // No transformed operand can introduce a new opcode into the scan.
    while(i+5<=data.size()){
        const auto op=data[i++];
        if((op&254)!=232){
            if(!extended || data.size()-i<5)continue;
            const auto m=data[i];
            if(!((op==15 && (m&240)==128) ||
                 ((op==0x8d || op==0x8b || op==0x89 || op==0xff) && (m&199)==5)))continue;
            ++i;
        }
        relocate<inverse>(data.data(),i);
        i+=4;
    }
}
// Encode from immutable input into scratch, decode in place.
template<bool inverse>
static void vectorAddresses(Input src,Output dst){
    size_t i=0;
#if defined(__AVX2__) || defined(_M_AVX2)
    auto eq=[](__m256i x,int k){return _mm256_cmpeq_epi8(x,_mm256_set1_epi8(char(k)));};
    auto mask=[](__m256i x,int k){return _mm256_and_si256(x,_mm256_set1_epi8(char(k)));};
    while(i+37<=src.size()){
        const size_t base=i;
        const auto p=src.data()+i;
        const auto op=_mm256_loadu_si256((const __m256i*)p);
        const auto m=_mm256_loadu_si256((const __m256i*)(p+1));
        auto rip=_mm256_or_si256(eq(mask(op,0xfd),0x89),_mm256_or_si256(eq(op,0x8d),eq(op,0xff)));
        auto pair=_mm256_or_si256(_mm256_and_si256(rip,eq(mask(m,0xc7),5)),
                                 _mm256_and_si256(eq(op,15),eq(mask(m,0xf0),128)));
        unsigned one=_mm256_movemask_epi8(eq(mask(op,254),232));
        unsigned hits=one|unsigned(_mm256_movemask_epi8(pair));
        if constexpr(!inverse)_mm256_storeu_si256((__m256i*)(dst.data()+i),op);
        i+=32;
        while(hits){
            unsigned k=std::countr_zero(hits);
            const auto arg=base+k+2-((one>>k)&1);
            const auto end=arg+4;
            if(end>=i){
                if constexpr(!inverse)std::memcpy(dst.data()+arg,src.data()+arg,4);
                // Last lane can also consume a second opcode byte beyond the store.
                if constexpr(!inverse)if(arg>i)dst[i]=src[i];
                relocate<inverse>(dst.data(),arg);
                i=end;
                break;
            }
            relocate<inverse>(dst.data(),arg);
            hits&=~0u<<unsigned(end-base);
        }
    }
#endif
    if constexpr(!inverse)if(i<src.size())std::memcpy(dst.data()+i,src.data()+i,src.size()-i);
    addresses<inverse>(dst,true,i);
}
