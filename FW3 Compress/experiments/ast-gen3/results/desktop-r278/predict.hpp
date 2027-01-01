// R296, private record kind 12. The stream always retains the original
// fourth byte. The model is only considered for large, aligned records.
namespace rgb {
inline __m128i fetch(const B* p){return _mm_loadu_si128((const __m128i*)p);}
inline __m128i greens(__m128i q){
    return _mm_shuffle_epi8(q,_mm_setr_epi8(1,-1,1,-1,5,-1,5,-1,9,-1,9,-1,13,-1,13,-1));
}
inline bool eligible(View x){
    if(x.size()<262144 || (x.size()&4095))return false;
    auto a=x[3];if(a!=0 && a!=255)return false;
    for(unsigned i=1;i<=8;++i)if(x[((x.size()/4-1)*i/8)*4+3]!=a)return false;
    // Estimate the number of changes in the lifted channels. A fixed
    // alpha byte alone is weak evidence, especially on numeric arrays.
    U changes=0;
    for(size_t i=0;i<16;++i){
        auto p=x.data()+((x.size()-144)/16/4)*4*i;
        auto prev=fetch(p);prev=_mm_sub_epi8(prev,greens(prev));
        for(unsigned j=16;j<=128;j+=16){
            auto q=fetch(p+j);q=_mm_sub_epi8(q,greens(q));
            auto same=_mm_cmpeq_epi8(q,_mm_alignr_epi8(q,prev,12));
            changes+=16-std::popcount(U(_mm_movemask_epi8(same)));
            prev=q;
        }
    }
    return changes>=4 && changes<=768;
}
inline bool forward(View x,B* out,B alpha){
    const size_t plane=x.size()/4;
    auto prev=_mm_setzero_si128(),diff=prev;
    auto constant=_mm_set1_epi8(char(alpha));
    for(size_t i=0;i<plane;i+=4){
        auto q=fetch(x.data()+i*4);
        diff=_mm_or_si128(diff,_mm_xor_si128(q,constant));
        q=_mm_sub_epi8(q,greens(q));
        auto before=_mm_alignr_epi8(q,prev,12);prev=q;
        q=_mm_sub_epi8(q,before);
        auto v=_mm_shuffle_epi8(q,_mm_setr_epi8(0,4,8,12,1,5,9,13,2,6,10,14,-1,-1,-1,-1));
        put(out+i,_mm_extract_epi32(v,0));put(out+i+plane,_mm_extract_epi32(v,1));
        put(out+i+plane*2,_mm_extract_epi32(v,2));
    }
    return (_mm_movemask_epi8(_mm_cmpeq_epi8(diff,_mm_setzero_si128()))&0x8888)==0x8888;
}
inline void inverse(const B* src,Out y,B alpha){
    const size_t plane=y.size()/4;
    auto prev=_mm_setzero_si128();
    for(size_t i=0;i<plane;i+=4){
        auto v=_mm_setr_epi32(load(src+i),load(src+i+plane),load(src+i+plane*2),0);
        auto q=_mm_shuffle_epi8(v,_mm_setr_epi8(0,4,8,-1,1,5,9,-1,2,6,10,-1,3,7,11,-1));
        q=_mm_add_epi8(q,_mm_slli_si128(q,4));
        q=_mm_add_epi8(q,_mm_slli_si128(q,8));
        q=_mm_add_epi8(q,prev);prev=_mm_shuffle_epi32(q,255);
        q=_mm_add_epi8(q,greens(q));
        _mm_storeu_si128((__m128i*)(y.data()+i*4),_mm_or_si128(q,_mm_set1_epi32(int(U(alpha)<<24))));
    }
}
}
namespace diffmap {
// The first bitmap marks non-empty 32-byte segments. Each active
// segment gets a second bitmap and a dense list of its nonzero bytes.
constexpr size_t tile=16384;
inline constexpr auto expand=[] {
    std::array<uint64_t,256> table{};
    for(unsigned i=0;i<256;++i)for(unsigned j=0;j<8;++j)
        if(i&(1<<j))table[i]|=uint64_t(255)<<(8*j);
    return table;
}();
inline size_t compact(View x,B* dst){
    alignas(32) B data[tile];
    auto out=dst;
    for(size_t i=0;i<x.size();i+=tile){
        auto n=std::min(tile,x.size()-i);
        if(!rgb::forward(x.subspan(i,n),data,x[3]))return 0;
        auto bytes=n*3/4;
        for(size_t j=0;j<bytes;j+=1024){
            auto head=out;out+=4;U active=0;
            for(unsigned k=0;k<32;++k){
                auto p=data+j+32*k;
                auto v=_mm256_load_si256((const __m256i*)p);
                U mask=~U(_mm256_movemask_epi8(_mm256_cmpeq_epi8(v,_mm256_setzero_si256())));
                if(!mask)continue;
                active|=1u<<k;
                put(out,mask);out+=4;
                for(unsigned m=0;m<32;m+=8){
                    U bits=B(mask>>m);
                    put(out,_pext_u64(key(p+m),expand[bits]));
                    out+=std::popcount(bits);
                }
            }
            put(head,active);
        }
    }
    return size_t(out-dst);
}
inline void restore(View in,Out y,B alpha){
    alignas(32) B data[tile];
    for(size_t i=0;i<y.size();i+=tile){
        auto n=std::min(tile,y.size()-i);auto bytes=n*3/4;
        std::memset(data,0,bytes);
        for(size_t j=0;j<bytes;j+=1024){
            need(in.size()>=4);auto active=load(in.data());in=in.subspan(4);
            while(active){
                U k=std::countr_zero(active);active&=active-1;
                auto p=data+j+32*k;
                need(in.size()>=4);auto mask=load(in.data());in=in.subspan(4);
                need(mask && in.size()>=size_t(std::popcount(mask)));
                for(unsigned m=0;m<32;m+=8){
                    U bits=B(mask>>m);size_t used=std::popcount(bits);
                    uint64_t v=0;
                    if(in.size()>=8)v=key(in.data());
                    else if(used)std::memcpy(&v,in.data(),used);
                    put(p+m,_pdep_u64(v,expand[bits]));in=in.subspan(used);
                }
            }
        }
        rgb::inverse(data,y.subspan(i,n),alpha);
    }
    need(in.empty());
}
}
