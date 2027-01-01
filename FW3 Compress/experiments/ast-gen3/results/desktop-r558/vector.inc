namespace triples {
using U=uint32_t;
static unsigned trial;
static thread_local unsigned active;
static thread_local bool changed;
inline U load(const Byte* p){U a;std::memcpy(&a,p,4);return a;}
inline void put(Byte* p,U a){std::memcpy(p,&a,4);}
inline bool hit(const Byte* p){
    U a=load(p),b=load(p+4);
    return b-a-1<65535 && load(p+12)-b<65536;
}
inline U phase(const Byte* p,U tail){
    for(U j=0;j<12;j+=4){
        auto q=p+j;
        if(hit(q) && hit(q+12) && hit(q+24) &&
           hit(q+tail) && hit(q+tail+12) && hit(q+tail+24))return j+48;
    }
    return 0;
}
inline __m128i transpose(__m128i v){
    return _mm_shuffle_epi8(v,_mm_setr_epi8(0,4,8,12,1,5,9,13,2,6,10,14,3,7,11,15));
}
inline __m128i prefix(__m128i v){
    v=_mm_add_epi32(v,_mm_slli_si128(v,4));
    return _mm_add_epi32(v,_mm_slli_si128(v,8));
}
template<bool inverse> inline void run(Byte* p,U rows){
    auto first=phase(p,60+12*rows);
    if(!first)return;
    p+=first;
    alignas(32) Byte tmp[16384];
    auto end=_mm_setzero_si128(),last=end;
    for(U i=0;i<rows;i+=4){
        if constexpr(!inverse){
            auto q=p+12*i;
            auto gather=[&](U k){
                auto r=q+k;
                return _mm_setr_epi32(load(r),load(r+12),load(r+24),load(r+36));
            };
            auto write=[&](U col,__m128i v){
                v=transpose(v);
                auto r=tmp+i+col*4*rows;
                put(r,_mm_cvtsi128_si32(v));put(r+rows,_mm_extract_epi32(v,1));
                put(r+2*rows,_mm_extract_epi32(v,2));put(r+3*rows,_mm_extract_epi32(v,3));
            };
            auto a=gather(0),b=gather(4),c=gather(8);
            write(0,_mm_sub_epi32(a,_mm_alignr_epi8(b,end,12)));
            write(1,_mm_sub_epi32(b,a));
            auto d=_mm_sub_epi32(c,_mm_alignr_epi8(c,last,12));
            write(2,_mm_xor_si128(_mm_slli_epi32(d,1),_mm_srai_epi32(d,31)));
            end=b;last=c;
        }else{
            auto read=[&](U col){
                auto q=p+i+col*4*rows;
                return transpose(_mm_setr_epi32(load(q),load(q+rows),load(q+2*rows),load(q+3*rows)));
            };
            auto d=read(0),l=read(1),v=read(2);
            auto b=_mm_add_epi32(_mm_shuffle_epi32(end,255),prefix(_mm_add_epi32(d,l)));
            auto a=_mm_sub_epi32(b,l);
            auto dc=_mm_xor_si128(_mm_srli_epi32(v,1),_mm_sub_epi32(_mm_setzero_si128(),_mm_and_si128(v,_mm_set1_epi32(1))));
            auto c=_mm_add_epi32(_mm_shuffle_epi32(last,255),prefix(dc));
            auto x=_mm_unpacklo_epi64(_mm_unpacklo_epi32(a,b),_mm_unpacklo_epi32(c,_mm_srli_si128(a,4)));
            auto y=_mm_alignr_epi8(_mm_unpackhi_epi32(a,b),_mm_unpacklo_epi32(b,c),8);
            auto z=_mm_unpacklo_epi64(_mm_unpackhi_epi32(c,_mm_shuffle_epi32(a,255)),_mm_srli_si128(_mm_unpackhi_epi32(b,c),8));
            auto q=(__m128i*)(tmp+12*i);
            _mm_store_si128(q,x);_mm_store_si128(q+1,y);_mm_store_si128(q+2,z);
            end=b;last=c;
        }
    }
    if constexpr(!inverse)changed=true;
    std::memcpy(p,tmp,12*rows);
}
template<bool inverse> inline void process(Output data,bool mapped){
    U m=active;
    if(!m || (mapped && m==6))return;
    U step=m==1?2048:m==2 || m==6?4096:m==3?8192:16384;
    for(size_t i=0;i+step<=data.size();i+=step){
        auto p=data.data()+i;
        if(m==5){
            if(phase(p,60+12*1344)){run<inverse>(p,1344);continue;}
            for(U j=0;j<16384;j+=4096)run<inverse>(p+j,j==12288?304:320);
        }else run<inverse>(p,((step-128)/12)&~15u);
    }
}
}
