namespace tiny {
using diffmap::tile;
constexpr uint64_t pairs=0x0303030303030303ull;
inline size_t pack(View x,B* dst){
    alignas(32) B data[tile];
    size_t prefix=x.size()*3/16;
    auto out=dst,extra=dst+prefix;
    for(size_t i=0;i<x.size();i+=tile){
        size_t n=std::min(tile,x.size()-i);
        if(!rgb::forward<false>(x.subspan(i,n),data,x[3]))return 0;
        for(size_t j=0;j<n*3/4;j+=32){
            auto v=_mm256_load_si256((const __m256i*)(data+j));
            auto hi=_mm256_subs_epu8(_mm256_add_epi8(v,_mm256_set1_epi8(1)),_mm256_set1_epi8(2));
            U mask=~U(_mm256_movemask_epi8(_mm256_cmpeq_epi8(hi,_mm256_setzero_si256())));
            auto p=data+j;
            put(out,_pext_u64(key(p),pairs)|(_pext_u64(key(p+8),pairs)<<16)|
                    (_pext_u64(key(p+16),pairs)<<32)|(_pext_u64(key(p+24),pairs)<<48));
            out+=8;
            if(mask){
                while(mask){
                    U k=std::countr_zero(mask);mask&=mask-1;
                    if(size_t(extra-dst)>=prefix+x.size()/64)return 0;
                    put(extra,U(i*3/4+j+k)|(U(p[k])<<24));extra+=4;
                }
            }
        }
    }
    return size_t(extra-dst);
}
inline void restore(View s,Out y,B alpha){
    alignas(32) B data[tile];
    size_t prefix=y.size()*3/16;
    need(s.size()>=prefix && s.size()<=prefix+y.size()/64 && !(s.size()&3));
    auto src=s.data();auto extra=s.subspan(prefix);
    size_t next=0;
    for(size_t i=0;i<y.size();i+=tile){
        size_t n=std::min(tile,y.size()-i),offset=i*3/4;
        for(size_t j=0;j<n*3/4;j+=32){
            auto v=key(src);src+=8;
            auto d=_mm256_setr_epi64x(_pdep_u64(v,pairs),_pdep_u64(v>>16,pairs),
                _pdep_u64(v>>32,pairs),_pdep_u64(v>>48,pairs));
            // Two-bit signed residuals. Code 2 requires an exception for a valid encoder.
            auto z=_mm256_sub_epi8(_mm256_xor_si256(d,_mm256_set1_epi8(2)),_mm256_set1_epi8(2));
            _mm256_store_si256((__m256i*)(data+j),z);
        }
        while(!extra.empty()){
            U v=load(extra.data());size_t pos=v&0xffffff;
            need(pos>=offset && pos>=next && pos<y.size()*3/4);
            if(pos>=offset+n*3/4)break;
            data[pos-offset]=B(v>>24);next=pos+1;extra=extra.subspan(4);
        }
        rgb::inverse<false>(data,y.subspan(i,n),alpha);
    }
    need(extra.empty());
}
}
