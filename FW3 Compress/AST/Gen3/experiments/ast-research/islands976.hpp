#pragma once
namespace islands976 {
using W=uint64_t;
constexpr unsigned chunk=4096,rows=chunk/8,marker=0xfffffc;
inline W word(const Byte* p){W v;std::memcpy(&v,p,8);return v;}
inline void put(Byte* p,W x){std::memcpy(p,&x,8);}
inline W changing(const Byte* p){
    auto base=_mm256_set1_epi64x(word(p));
    auto x=_mm256_setzero_si256();
    auto read=[&](unsigned i){return _mm256_loadu_si256((const __m256i*)(p+i));};
    for(unsigned i=0;i<128;i+=32)x=_mm256_or_si256(x,_mm256_xor_si256(base,read(i)));
    auto check=_mm_or_si128(_mm256_castsi256_si128(x),_mm256_extracti128_si256(x,1));
    if((_mm_cvtsi128_si64(check)|_mm_extract_epi64(check,1))==-1)return ~W(0);
    for(unsigned i=128;i<chunk;i+=32)x=_mm256_or_si256(x,_mm256_xor_si256(base,read(i)));
    auto a=_mm_or_si128(_mm256_castsi256_si128(x),_mm256_extracti128_si256(x,1));
    return _mm_cvtsi128_si64(a)|_mm_extract_epi64(a,1);
}
struct alignas(32) Maps976{Byte pack[16],unpack[16];};
constexpr auto permutations=[]{
    std::array<Maps976,256> result{};
    for(unsigned mask=0;mask<256;++mask){
        auto& z=result[mask];
        unsigned next=0;
        for(unsigned i=0;i<16;++i){
            z.unpack[i]=128;
            if(mask&(1u<<(i%8))){
                z.pack[next]=Byte(i);
                z.unpack[i]=Byte(next++);
            }
        }
    }
    return result;
}();
inline const Maps976* maps976(W m){
    if((m&0x0101010101010101ull)*255!=m)return nullptr;
    return &permutations[unsigned(_pext_u64(m,0x0101010101010101ull))];
}
template<int N> inline void saveBytes(Byte* dst,const Byte* p,W mask){
    if(auto table=maps976(mask)){
        const auto shuffle=_mm_load_si128((const __m128i*)table->pack);
        for(unsigned i=0;i<rows-2;i+=2){
            auto v=_mm_loadu_si128((const __m128i*)(p+8*i));
            _mm_storeu_si128((__m128i*)(dst+N*i),_mm_shuffle_epi8(v,shuffle));
        }
        for(unsigned i=rows-2;i<rows;i++){
            W v=_pext_u64(word(p+i*8),mask);
            std::memcpy(dst+i*N,&v,N);
        }
        return;
    }
    for(unsigned i=0;i<rows;i++){
        W v=_pext_u64(word(p+i*8),mask);
        std::memcpy(dst+i*N,&v,N);
    }
}
template<int N> inline void loadBytes(Byte* dst,const Byte* p,W mask,W base){
    if(auto table=maps976(mask)){
        const auto shuffle=_mm_load_si128((const __m128i*)table->unpack),c=_mm_set1_epi64x(base);
        for(unsigned i=0;i<rows-2;i+=2){
            auto v=_mm_loadu_si128((const __m128i*)(p+N*i));
            _mm_storeu_si128((__m128i*)(dst+8*i),_mm_or_si128(c,_mm_shuffle_epi8(v,shuffle)));
        }
        for(unsigned i=rows-2;i<rows;i++){
            W v=0;
            std::memcpy(&v,p+i*N,N);
            put(dst+i*8,base|_pdep_u64(v,mask));
        }
        return;
    }
    for(unsigned i=0;i<rows;i++){
        W v=0;
        std::memcpy(&v,p+i*N,N);
        put(dst+i*8,base|_pdep_u64(v,mask));
    }
}
inline void crush(Byte* dst,const Byte* p,W mask,unsigned bits){
    if(!bits)return;
    if(bits==48)return saveBytes<6>(dst,p,mask);
    if(bits==32)return saveBytes<4>(dst,p,mask);
    if(bits==56)return saveBytes<7>(dst,p,mask);
    if(bits==40)return saveBytes<5>(dst,p,mask);
    W buf=0;unsigned have=0;
    for(unsigned i=0;i<rows;++i){
        auto v=_pext_u64(word(p+8*i),mask);
        buf|=v<<have;
        have+=bits;
        if(have>=64){
            put(dst,buf);dst+=8;have-=64;
            buf=have?v>>(bits-have):0;
        }
    }
}
template<unsigned N,bool events> inline void lanes998(Byte* dst,const Byte* p,W mask,W state,unsigned bits,const W* changes){
    const unsigned last=N*bits/8-8;
    const unsigned bound=N-(64+bits-1)/bits;
    unsigned i=0;
    for(;i<bound;i++){
        unsigned at=i*bits;
        W v=word(p+(at>>3))>>(at&7);
        if constexpr(events)state^=changes[i];
        put(dst+8*i,state|_pdep_u64(v,mask));
    }
    for(;i<N;i++){
        unsigned at=i*bits,off=std::min(at>>3,last);
        W v=word(p+off)>>(at-8*off);
        if constexpr(events)state^=changes[i];
        put(dst+8*i,state|_pdep_u64(v,mask));
    }
}
inline void expand(Byte* dst,const Byte* p,W mask,W base,unsigned bits){
    if(bits==48)return loadBytes<6>(dst,p,mask,base);
    if(bits==32)return loadBytes<4>(dst,p,mask,base);
    if(bits==56)return loadBytes<7>(dst,p,mask,base);
    if(bits==40)return loadBytes<5>(dst,p,mask,base);
    if(!bits){
        auto x=_mm256_set1_epi64x(base);
        for(unsigned i=0;i<chunk;i+=32)_mm256_storeu_si256((__m256i*)(dst+i),x);
        return;
    }
    if(bits<=56)return lanes998<rows,false>(dst,p,mask,base,bits,nullptr);
    W buf=0;unsigned have=0;
    for(unsigned i=0;i<rows;i++){
        W v=buf;
        if(have<bits){
            auto hi=word(p);p+=8;
            v|=hi<<have;buf=hi>>(bits-have);have+=64;
        }else buf>>=bits;
        have-=bits;
        put(dst+8*i,base|_pdep_u64(v,mask));
    }
}
// Temporary space comes from the 4 MiB filter buffer, after baseCompress.
__declspec(noinline) static size_t pack(Byte* out,const Byte* p,unsigned n,unsigned last,Byte* tmp){
    if(n<chunk || n>131072)return 0;
    unsigned groups=n/chunk,bitmap=0,pos=10,rawStart=0;
    for(unsigned j=0;j<groups;j++){
        auto q=p+j*chunk;
        auto mask=changing(q);
        unsigned bits=std::popcount(mask);
        if(bits>63)continue;
        auto gap=j*chunk-rawStart;
        if(gap){std::memcpy(tmp+pos,p+rawStart,gap);pos+=gap;}
        bitmap|=1u<<j;
        put(tmp+pos,mask);put(tmp+pos+8,word(q)&~mask);
        crush(tmp+pos+16,q,mask,bits);
        pos+=16+64*bits;rawStart=(j+1)*chunk;
    }
    if(!bitmap || pos>=rawStart)return 0;
    if(rawStart<n)std::memcpy(tmp+pos,p+rawStart,n-rawStart);
    pos+=n-rawStart;
    wide::store24(tmp,marker);wide::store24(tmp+3,n);std::memcpy(tmp+6,&bitmap,4);
    wide::store24(out,last|4|(pos<<3));
    std::memcpy(out+3,tmp,pos);
    return pos+3;
}
// Included inside islands976. Each sparse field stores its initial bit
// once, then strictly ordered rows where the decoder toggles that bit.
constexpr unsigned flipTag=1u<<23,span990=2048;
static inline W group990(const Byte* p){
    auto a=_mm256_loadu_si256((const __m256i*)p);
    auto b=_mm256_loadu_si256((const __m256i*)(p+32));
    auto c=_mm256_set1_epi64x(word(p));
    auto v=_mm256_or_si256(_mm256_xor_si256(a,c),_mm256_xor_si256(b,c));
    auto q=_mm_or_si128(_mm256_castsi256_si128(v),_mm256_extracti128_si256(v,1));
    return _mm_cvtsi128_si64(q)|_mm_extract_epi64(q,1);
}
static unsigned tile990(Byte* dst,const Byte* p){
    W once=0,twice=0;
    for(unsigned j=0;j<8;j++){
        W stable=~group990(p+256*j);
        twice|=once&stable;once|=stable;
    }
    if(!twice)return 0;
    W dense=~twice;
    // Only measure positions in lanes stable on at least two samples.
    Byte counts[64]{},positions[64][31];
    W prev=word(p),used=0;
    for(unsigned j=1;j<256;j++){
        auto v=word(p+j*8);
        W d=(prev^v)&~dense;prev=v;
        used|=d;
        while(d){
            unsigned i=std::countr_zero(d);
            if(counts[i]==31){dense|=W(1)<<i;if(!~dense)return 0;}
            else positions[i][counts[i]++]=Byte(j);
            d&=d-1;
        }
    }
    used&=~dense;
    unsigned bits=std::popcount(dense);
    unsigned at=24+32*bits;
    for(W rem=used;rem;rem&=rem-1){
        unsigned i=std::countr_zero(rem);
        auto n=counts[i];if(at+n+1>=span990)return 0;
        dst[at++]=n;std::memcpy(dst+at,positions[i],n);at+=n;
    }
    put(dst,dense);put(dst+8,word(p)&~dense);put(dst+16,used);
    if(bits){
        W buf=0;unsigned have=0;auto q=dst+24;
        for(unsigned i=0;i<256;i++){
            W v=_pext_u64(word(p+8*i),dense);
            buf|=v<<have;have+=bits;
            if(have>=64){
                put(q,buf);q+=8;have-=64;
                buf=have?v>>(bits-have):0;
            }
        }
    }
    return at;
}
__declspec(noinline) static unsigned pack990(Byte* out,const Byte* p,unsigned n,unsigned last){
    if(n<span990 || n>16320)return 0;
    unsigned bitmap=0,pos=13,i=0;
    for(;i+span990<=n;i+=span990){
        auto len=tile990(out+pos,p+i);
        if(len){bitmap|=1u<<(i/span990);pos+=len;}
        else{std::memcpy(out+pos,p+i,span990);pos+=span990;}
    }
    if(!bitmap || pos>=i+3)return 0;
    if(i<n)std::memcpy(out+pos,p+i,n-i);
    pos+=n-i;
    wide::store24(out,last|4|((pos-3)<<3));
    wide::store24(out+3,marker);wide::store24(out+6,n|flipTag);
    std::memcpy(out+9,&bitmap,4);
    return pos;
}
__declspec(noinline) static size_t open990(Byte* dst,size_t cap,const Byte* src,unsigned n,size_t size){
    if(n>cap || n<span990 || n>16320 || size<10 || size>=n)return 0;
    unsigned bm;std::memcpy(&bm,src+6,4);
    if(!bm || (bm>>(n/span990)))return 0;
    unsigned pos=10,i=0;
    for(;i+span990<=n;i+=span990){
        if(!(bm&(1u<<(i/span990)))){
            if(size-pos<span990)return 0;
            std::memcpy(dst+i,src+pos,span990);pos+=span990;continue;
        }
        if(size-pos<24)return 0;
        auto start=pos;
        W mask=word(src+pos),state=word(src+pos+8),used=word(src+pos+16);
        unsigned bits=std::popcount(mask);
        if((mask&(state|used)) || bits==64 || size-pos<24+32*bits)return 0;
        auto q=src+pos+24;pos+=24+32*bits;
        W events[256]{};
        for(W rem=used;rem;rem&=rem-1){
            W bit=rem&-rem;
            if(pos==size)return 0;
            unsigned k=src[pos++],prev=0;
            if(!k || k>31 || size-pos<k)return 0;
            for(unsigned j=0;j<k;j++){
                unsigned r=src[pos++];if(r<=prev)return 0;
                events[r]|=bit;prev=r;
            }
        }
        if(pos-start>=span990)return 0;
        if(bits && bits<=56){
            lanes998<256,true>(dst+i,q,mask,state,bits,events);continue;
        }
        W buf=0;unsigned have=0;
        for(unsigned j=0;j<256;j++){
            W v=buf;
            if(have<bits){
                W hi=word(q);q+=8;
                v|=hi<<have;buf=hi>>(bits-have);have+=64;
            }else buf>>=bits;
            have-=bits;state^=events[j];
            put(dst+i+j*8,state|_pdep_u64(v,mask));
        }
    }
    if(size-pos!=n-i)return 0;
    if(i<n)std::memcpy(dst+i,src+pos,n-i);
    return n;
}

}
// Delta-coded bytes with stride chosen from samples, independent of filenames.
extern "C" {
#include "common/huf.h"
}
// Two independent byte alphabets. No partial final word in this mode.
namespace gap1002 {
using W=uint64_t;
using islands976::word;
using islands976::put;
constexpr W lanes=0x0101010101010101ull;
static constexpr auto byteMask=[]{
    std::array<W,256> v{};
    for(unsigned i=0;i<256;i++)for(unsigned j=0;j<8;j++)if((i>>j)&1)v[i]|=W(255)<<(j*8);
    return v;
}();
static inline unsigned encode(Byte* dst,unsigned n,const Byte* p){
    HUF_CREATE_STATIC_CTABLE(table,255);
    HUF_repeat rep=HUF_repeat_none;
    alignas(8) Byte work[HUF_WORKSPACE_SIZE];
    auto z=HUF_compress4X_repeat(dst,n,p,n,255,11,work,sizeof work,table,&rep,HUF_flags_bmi2);
    return z>1 && z<n?unsigned(z):0;
}
template<unsigned B> __declspec(noinline) static unsigned compact(Byte* dst,Byte* src,unsigned n,unsigned last,unsigned stride){
    if(n%8)return 0;
    alignas(32) Byte marks[4096],values[16384];
    unsigned count=0;
    unsigned i=0;
    if constexpr(B==1){
        for(;i+32<=n;i+=32){
            auto v=_mm256_loadu_si256((const __m256i*)(src+i));
            unsigned mask=~_mm256_movemask_epi8(_mm256_cmpeq_epi8(v,_mm256_setzero_si256()));
            std::memcpy(marks+i/8,&mask,4);
            for(unsigned k=0;k<4;k++){
                unsigned m=(mask>>(k*8))&255;
                put(values+count+std::popcount(mask&((1u<<(k*8))-1)),_pext_u64(word(src+i+k*8),byteMask[m]));
            }
            count+=std::popcount(mask);
        }
    }
    if constexpr(B==2){
        const auto one=_mm_set1_epi8(1),three=_mm_set1_epi8(3);
        const auto map=_mm_setr_epi8(1,0,2,3,0,0,0,0,0,0,0,0,0,0,0,0);
        for(;i+16<=n;i+=16){
            auto x=_mm_loadu_si128((const __m128i*)(src+i));
            auto index=_mm_shuffle_epi8(map,_mm_min_epu8(_mm_add_epi8(x,one),three));
            unsigned m=_mm_movemask_epi8(_mm_cmpeq_epi8(index,three));
            auto pairs=_mm_maddubs_epi16(index,_mm_set1_epi16(0x0401));
            auto quads=_mm_madd_epi16(pairs,_mm_set1_epi32(0x00100001));
            auto low=_mm_shuffle_epi8(quads,_mm_setr_epi8(0,4,8,12,0,0,0,0,0,0,0,0,0,0,0,0));
            unsigned h=_mm_cvtsi128_si32(low);
            std::memcpy(marks+i/4,&h,4);
            auto u=_pext_u64(_mm_cvtsi128_si64(x),byteMask[m&255]);
            auto v=_pext_u64(_mm_extract_epi64(x,1),byteMask[m>>8]);
            put(values+count,u);
            put(values+count+std::popcount(m&255),v);
            count+=std::popcount(m);
        }
    }
    for(;i<n;i+=8){
        auto x=word(src+i);
        unsigned m;
        if constexpr(B==1){
            auto y=_mm_cvtsi64_si128(x);
            m=~_mm_movemask_epi8(_mm_cmpeq_epi8(y,_mm_setzero_si128()))&255;
            marks[i/8]=Byte(m);
        }else{
            auto y=_mm_cvtsi64_si128(x);
            auto one=_mm_set1_epi8(1);
            auto small=_mm_min_epu8(_mm_add_epi8(y,one),_mm_set1_epi8(3));
            auto map=_mm_setr_epi8(1,0,2,3,0,0,0,0,0,0,0,0,0,0,0,0);
            auto index=_mm_shuffle_epi8(map,small);
            m=unsigned(_mm_movemask_epi8(_mm_cmpeq_epi8(index,_mm_set1_epi8(3))))&255;
            auto h=uint16_t(_pext_u64(_mm_cvtsi128_si64(index),lanes*3));
            std::memcpy(marks+i/4,&h,2);
        }
        put(values+count,_pext_u64(x,byteMask[m]));
        count+=std::popcount(m);
    }
    if(count<128 || count>n-n/16)return 0;
    auto head=encode(dst+14,n*B/8,marks);
    if(!head || head+11+count>n)return 0;
    auto body=encode(dst+14+head,count,values);
    if(!body || head+body+11>=n)return 0;
    wide::store24(dst,last|4|((head+body+11)<<3));
    wide::store24(dst+3,islands976::marker);
    wide::store24(dst+6,n|0x400000);
    dst[9]=Byte(stride|(B<<6));
    dst[10]=Byte(head);dst[11]=Byte(head>>8);
    dst[12]=Byte(count);dst[13]=Byte(count>>8);
    return head+body+14;
}
template<unsigned B> __declspec(noinline) static bool expand(Byte* dst,unsigned n,const Byte* p,size_t z){
    if(n%8 || z<19)return false;
    unsigned head=p[7]+256u*p[8],count=p[9]+256u*p[10];
    if(head<4 || head>=n*B/8 || head+15>z || count<128 || count>n-n/16 || z-11-head>=count)return false;
    alignas(32) Byte marks[4096];
    alignas(32) static thread_local Byte values[16384];
    thread_local static HUF_DTable table[HUF_DTABLE_SIZE(HUF_TABLELOG_MAX)];
    thread_local static unsigned work[HUF_DECOMPRESS_WORKSPACE_SIZE_U32];
    auto dec=[&](Byte* o,unsigned len,const Byte* q,size_t c){
        table[0]=HUF_TABLELOG_MAX*0x01000001u;
        return HUF_decompress4X_hufOnly_wksp(table,o,len,q,c,work,sizeof work,HUF_flags_bmi2)==len;
    };
    if(!dec(marks,n*B/8,p+11,head) || !dec(values,count,p+11+head,z-11-head))return false;
    unsigned pos=0,i=0;
    if constexpr(B==2){
        auto lo=_mm_setr_epi8(0,-1,1,0,0,-1,1,0,0,-1,1,0,0,-1,1,0);
        auto hi=_mm_setr_epi8(0,0,0,0,-1,-1,-1,-1,1,1,1,1,0,0,0,0);
        for(;i+16<=n;i+=16){
            unsigned h;std::memcpy(&h,marks+i/4,4);
            unsigned m=_pext_u32(h&(h>>1),0x55555555u);
            auto x=_mm_cvtsi32_si128(h);
            auto q=_mm_and_si128(_mm_unpacklo_epi8(x,_mm_srli_epi16(x,4)),_mm_set1_epi8(15));
            auto bias=_mm_unpacklo_epi8(_mm_shuffle_epi8(lo,q),_mm_shuffle_epi8(hi,q));
            auto a=_pdep_u64(word(values+pos),byteMask[m&255]);
            auto b=_pdep_u64(word(values+pos+std::popcount(m&255)),byteMask[m>>8]);
            auto v=_mm_set_epi64x(b,a);
            _mm_storeu_si128((__m128i*)(dst+i),_mm_or_si128(v,bias));
            pos+=std::popcount(m);
        }
    }
    for(;i<n;i+=8){
        unsigned m;
        W bias=0;
        if constexpr(B==1)m=marks[i/8];
        else{
            uint16_t h;std::memcpy(&h,marks+i/4,2);
            m=_pext_u32(h&(h>>1),0x5555u);
            auto map=_mm_setr_epi8(0,-1,1,0,0,0,0,0,0,0,0,0,0,0,0,0);
            bias=_mm_cvtsi128_si64(_mm_shuffle_epi8(map,_mm_cvtsi64_si128(_pdep_u64(h,lanes*3))));
        }
        // pos<=i, even when the mask is corrupt. All loads stay in the array.
        put(dst+i,bias|_pdep_u64(word(values+pos),byteMask[m]));
        pos+=std::popcount(m);
    }
    if(pos!=count){std::memset(dst,0,n);return false;}
    return true;
}
}

namespace phase995 {
constexpr unsigned tag=0x400000;
static inline unsigned choose(const Byte* p,unsigned n,unsigned& level){
    unsigned best=0,score=0;
    for(unsigned stride:{1u,2u,3u,4u,6u,8u,12u,16u}){
        auto sum=_mm256_setzero_si256();
        for(unsigned i=0;i<6;i++){
            auto q=p+16+((n-48)*i)/5;
            auto a=_mm256_loadu_si256((const __m256i*)q);
            auto b=_mm256_loadu_si256((const __m256i*)(q-stride));
            auto x=_mm256_abs_epi8(_mm256_sub_epi8(a,b));
            sum=_mm256_add_epi8(sum,_mm256_subs_epu8(_mm256_set1_epi8(24),x));
        }
        auto v=_mm256_sad_epu8(sum,_mm256_setzero_si256());
        auto q=_mm_add_epi64(_mm256_castsi256_si128(v),_mm256_extracti128_si256(v,1));
        unsigned grade=unsigned(_mm_cvtsi128_si64(q)+_mm_extract_epi64(q,1));
        if(grade>score)score=grade,best=stride;
    }
    level=score;return best;
}
template<unsigned S> static inline void undo(Byte* p,unsigned n){
    static constexpr auto lut=[](){
        std::array<Byte,16> a{};
        for(unsigned j=0;j<16;j++)a[j]=Byte(16-S+j%S);
        return a;
    }();
    auto index=_mm_loadu_si128((const __m128i*)lut.data());
    unsigned j=0;auto prev=_mm_setzero_si128();
    for(;j+16<=n;j+=16){
        auto v=_mm_loadu_si128((const __m128i*)(p+j));
        if constexpr(S<16)v=_mm_add_epi8(v,_mm_slli_si128(v,S));
        if constexpr(2*S<16)v=_mm_add_epi8(v,_mm_slli_si128(v,2*S));
        if constexpr(4*S<16)v=_mm_add_epi8(v,_mm_slli_si128(v,4*S));
        if constexpr(8*S<16)v=_mm_add_epi8(v,_mm_slli_si128(v,8*S));
        prev=_mm_add_epi8(v,_mm_shuffle_epi8(prev,index));
        _mm_storeu_si128((__m128i*)(p+j),prev);
    }
    for(;j<n;j++)p[j]=Byte(p[j]+p[j-S]);
}
__declspec(noinline) static unsigned pack(Byte* dst,const Byte* p,unsigned n,unsigned last,Byte* scratch,unsigned s){
    if(n<4096 || n>16320)return 0;
    if(!s)return 0;
    std::memcpy(scratch,p,s);
    unsigned i=s;
    for(;i+32<=n;i+=32){
        auto x=_mm256_loadu_si256((const __m256i*)(p+i));
        auto y=_mm256_loadu_si256((const __m256i*)(p+i-s));
        _mm256_storeu_si256((__m256i*)(scratch+i),_mm256_sub_epi8(x,y));
    }
    for(;i<n;i++)scratch[i]=Byte(p[i]-p[i-s]);
    if(!(n&7)){
        unsigned zeros=0,unit=0;
        for(unsigned k=0;k<8;k++){
            auto q=scratch+(n-32)*k/7;
            auto v=_mm256_loadu_si256((const __m256i*)q);
            auto a=_mm256_cmpeq_epi8(v,_mm256_setzero_si256());
            auto b=_mm256_cmpeq_epi8(_mm256_abs_epi8(v),_mm256_set1_epi8(1));
            zeros+=std::popcount(unsigned(_mm256_movemask_epi8(a)));
            unit+=std::popcount(unsigned(_mm256_movemask_epi8(b)));
        }
        unsigned z=(zeros>=160 || 16*unit<256-zeros)?
            gap1002::compact<1>(dst,scratch,n,last,s):
            gap1002::compact<2>(dst,scratch,n,last,s);
        if(z)return z;
    }
    HUF_CREATE_STATIC_CTABLE(table,255);
    HUF_repeat rep=HUF_repeat_none;
    alignas(8) Byte work[HUF_WORKSPACE_SIZE];
    auto z=HUF_compress4X_repeat(dst+10,n,scratch,n,255,11,work,sizeof work,table,&rep,HUF_flags_bmi2);
    if(z<=1 || z>=n-7)return 0;
    wide::store24(dst,last|4|(unsigned(z+7)<<3));
    wide::store24(dst+3,islands976::marker);
    wide::store24(dst+6,n|tag);
    dst[9]=Byte(s);
    return unsigned(10+z);
}
__declspec(noinline) static size_t read(Byte* dst,size_t cap,const Byte* p,unsigned n,size_t z){
    if(n<4096 || n>16320 || n>cap || z<10 || z>=n)return 0;
    unsigned stride=p[6]&63;
    if(stride>16 || !(0x1115eu&(1u<<stride)))return 0;
    switch(p[6]>>6){
    case 1: if(!gap1002::expand<1>(dst,n,p,z))return 0;break;
    case 2: if(!gap1002::expand<2>(dst,n,p,z))return 0;break;
    case 3:return 0;
    default:{
    thread_local static HUF_DTable table[HUF_DTABLE_SIZE(HUF_TABLELOG_MAX)];
    thread_local static unsigned work[HUF_DECOMPRESS_WORKSPACE_SIZE_U32];
    table[0]=HUF_TABLELOG_MAX*0x01000001u;
    if(HUF_decompress4X_hufOnly_wksp(table,dst,n,p+7,z-7,work,sizeof work,HUF_flags_bmi2)!=n)return 0;
    }}
    switch(stride){
#define UNDO995(k) case k:undo<k>(dst,n);break
        UNDO995(1);UNDO995(2);UNDO995(3);UNDO995(4);UNDO995(6);UNDO995(8);UNDO995(12);UNDO995(16);
#undef UNDO995
        default:return 0;
    }
    return n;
}
}

namespace islands976 {
extern "C" size_t decode976(Byte* dst,size_t cap,const Byte* src,size_t size){
    if(!dst || size<10)return 0;
    auto n=wide::load24(src+3);
    if(n&0x200000u){
        n^=0x200000u;
        if(n<4096 || n>16320 || n>cap || size>=n || size<10)return 0;
        thread_local static HUF_DTable table[HUF_DTABLE_SIZE(HUF_TABLELOG_MAX)];
        thread_local static unsigned work[HUF_DECOMPRESS_WORKSPACE_SIZE_U32];
        table[0]=HUF_TABLELOG_MAX*0x01000001u;
        return HUF_decompress4X_hufOnly_wksp(table,dst,n,src+6,size-6,work,sizeof work,HUF_flags_bmi2)==n?n:0;
    }
    if(n&phase995::tag)return phase995::read(dst,cap,src,n^phase995::tag,size);
    if(n&flipTag)return open990(dst,cap,src,n^flipTag,size);
    if(n>cap || n>131072 || n<chunk || size>=n)return 0;
    unsigned bitmap;std::memcpy(&bitmap,src+6,4);
    unsigned groups=n/chunk;
    if(!bitmap || (groups<32 && bitmap>>groups))return 0;
    unsigned pos=10;
    for(unsigned j=0;j<groups;++j){
        auto out=dst+chunk*j;
        if(bitmap&(1u<<j)){
            if(size-pos<16)return 0;
            auto mask=word(src+pos),base=word(src+pos+8);
            unsigned bits=std::popcount(mask);
            pos+=16;
            if((base&mask) || bits==64 || size-pos<64*bits)return 0;
            expand(out,src+pos,mask,base,bits);
            pos+=64*bits;
        }else{
            if(size-pos<chunk)return 0;
            std::memcpy(out,src+pos,chunk);pos+=chunk;
        }
    }
    if(size-pos!=n%chunk)return 0;
    if(n%chunk)std::memcpy(dst+groups*chunk,src+pos,n%chunk);
    return n;
}
}
