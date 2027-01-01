// Private lane transform for 32-bit records. Last byte is invariant.
// Predictor and color lifting are modulo 256, including signed deltas.
namespace rgb {
inline unsigned trial;
inline bool eligible(View x){
    if((x.size()&15) || x.size()<262144)return false;
    const auto a=x[3];
    if(a!=0 && a!=255)return false;
    for(unsigned i=1;i<=8;++i)if(x[((x.size()/4-1)*i/8)*4+3]!=a)return false;
    auto diff=_mm_setzero_si128(),ref=_mm_set1_epi8(char(a));
    for(size_t i=0;i<x.size();i+=16)
        diff=_mm_or_si128(diff,_mm_xor_si128(lanes::fetch(x.data()+i),ref));
    return (_mm_movemask_epi8(_mm_cmpeq_epi8(diff,_mm_setzero_si128()))&0x8888)==0x8888;
}
inline __m128i greens(__m128i q){
    return _mm_shuffle_epi8(q,_mm_setr_epi8(1,-1,1,-1,5,-1,5,-1,9,-1,9,-1,13,-1,13,-1));
}
inline void forward(View x,B* out,unsigned mode){
    const size_t plane=x.size()/4;
    auto prev=_mm_setzero_si128();
    for(size_t i=0;i<plane;i+=4){
        auto q=lanes::fetch(x.data()+i*4);
        if(mode>=3)q=_mm_sub_epi8(q,greens(q));
        if(mode>=2 && mode!=5){
            auto before=_mm_alignr_epi8(q,prev,12);prev=q;
            q=_mm_sub_epi8(q,before);
        }
        if(mode>=4){
            auto v=_mm_shuffle_epi8(q,_mm_setr_epi8(0,4,8,12,1,5,9,13,2,6,10,14,-1,-1,-1,-1));
            put(out+i,_mm_extract_epi32(v,0));put(out+i+plane,_mm_extract_epi32(v,1));
            put(out+i+plane*2,_mm_extract_epi32(v,2));
        }else{
            auto v=_mm_shuffle_epi8(q,_mm_setr_epi8(0,1,2,4,5,6,8,9,10,12,13,14,-1,-1,-1,-1));
            lanes::store(out+i*3,v); // scratch holds at least n bytes
        }
    }
}
inline void inverse(const B* src,Out y,unsigned mode,B alpha){
    const size_t plane=y.size()/4;
    auto prev=_mm_setzero_si128();
    for(size_t i=0;i<plane;i+=4){
        __m128i q;
        if(mode>=4){
            auto v=_mm_setr_epi32(load(src+i),load(src+i+plane),load(src+i+plane*2),0);
            q=_mm_shuffle_epi8(v,_mm_setr_epi8(0,4,8,-1,1,5,9,-1,2,6,10,-1,3,7,11,-1));
        }else{
            auto v=lanes::fetch(src+i*3); // zeroed guard in decode scratch
            q=_mm_shuffle_epi8(v,_mm_setr_epi8(0,1,2,-1,3,4,5,-1,6,7,8,-1,9,10,11,-1));
        }
        if(mode>=2 && mode!=5){
            q=_mm_add_epi8(q,_mm_slli_si128(q,4));
            q=_mm_add_epi8(q,_mm_slli_si128(q,8));
            q=_mm_add_epi8(q,prev);prev=_mm_shuffle_epi32(q,255);
        }
        if(mode>=3)q=_mm_add_epi8(q,greens(q));
        lanes::store(y.data()+i*4,_mm_or_si128(q,_mm_set1_epi32(int(U(alpha)<<24))));
    }
}
}
