// x86-64 research kernels for bounded literal blocks. No platform APIs.
#include <algorithm>
#include <bit>
#include <cstdint>
#include <cstring>
#include <immintrin.h>
extern "C" {
#include "common/huf.h"
size_t ast_literal_bits(void*,size_t,const void*,size_t,const HUF_CElt*,int);
}
namespace hp {
using W=uint64_t;
using B=unsigned char;
static_assert(sizeof(HUF_CElt)==sizeof(W) && std::endian::native==std::endian::little);
template<unsigned lanes,class T,unsigned order=0>
static size_t hist(unsigned* dst,unsigned* high,const void* src,size_t n){
    // For 4 or 8 independent rows no individual counter can reach 65536.
    // Widen before the final sum. Avoid 16-bit overflow on constant data.
    alignas(64) T h[lanes][256]{};
    auto p=static_cast<const B*>(src);
    size_t i=0;
    if constexpr(order==1){
        const auto step=n/lanes;
        for(;i<step;++i)for(unsigned j=0;j<lanes;++j)++h[j][p[step*j+i]];
        i*=lanes;
    }else{
        for(;n-i>=16;i+=16){
            for(unsigned j=0;j<16;j+=4){
                if constexpr(order==2){
                    unsigned v;std::memcpy(&v,p+i+j,4);
                    for(unsigned k=0;k<4;++k)++h[(j+k)%lanes][B(v>>(8*k))];
                }else for(unsigned k=0;k<4;++k)++h[(j+k)%lanes][p[i+j+k]];
            }
        }
    }
    for(;i<n;++i)++h[0][p[i]];
    __m256i peak=_mm256_setzero_si256();
    for(unsigned j=0;j<256;j+=8){
        auto v=_mm256_setzero_si256();
        for(unsigned k=0;k<lanes;++k){
            if constexpr(sizeof(T)==2)
                v=_mm256_add_epi32(v,_mm256_cvtepu16_epi32(_mm_load_si128((const __m128i*)&h[k][j])));
            else v=_mm256_add_epi32(v,_mm256_load_si256((const __m256i*)&h[k][j]));
        }
        peak=_mm256_max_epu32(peak,v);
        _mm256_storeu_si256((__m256i*)(dst+j),v);
    }
    unsigned last=255,largest=0;
    while(last && !dst[last])--last;
    *high=last;
    alignas(32) unsigned tops[8];_mm256_store_si256((__m256i*)tops,peak);
    for(auto t:tops)largest=std::max(largest,t);
    return largest;
}
struct Group{W code;unsigned bits;};
template<unsigned n>
inline Group combine(const B* p,const HUF_CElt* t){
    if constexpr(n==1){
        W x=t[*p];return {x,unsigned(x)};
    }else{
        const auto a=combine<n/2>(p,t),b=combine<n-n/2>(p+n/2,t);
        return {a.code|(b.code>>(a.bits&63)),a.bits+b.bits};
    }
}
// The sum of the lengths lives in the low byte. The code ends at the
// most significant bit. Store complete bytes and retain up to seven bits.
template<unsigned width,unsigned unroll,bool adaptive>
static size_t stream(B* dst,const B* p,size_t n,const HUF_CElt* t){
    W bits=0;unsigned total=0;
    auto emit=[&](Group group){
        const unsigned count=group.bits&63;
        const unsigned pending=(total&7)+count;
        bits=(bits>>count)|(group.code&~W(15));
        auto v=bits>>((0u-pending)&63);
        std::memcpy(dst+(total>>3),&v,8);
        total+=count;
    };
    auto put=[&](const B* ptr){
        if constexpr(adaptive){
            const auto a=combine<width/2>(ptr,t);
            const auto b=combine<width-width/2>(ptr+width/2,t);
            const unsigned k=(a.bits+b.bits)&255;
            if(k>56){emit(b);emit(a);}
            else emit({a.code|(b.code>>(a.bits&63)),k});
        }else emit(combine<width>(ptr,t));
    };
    while(n>=unroll*width){
        for(unsigned j=0;j<unroll;++j){n-=width;put(p+n);}
    }
    while(n>=width){n-=width;put(p+n);}
    while(n)emit(combine<1>(p+--n,t));
    bits=(bits>>1)|(W(1)<<63);
    W last=bits>>(63-(total&7));std::memcpy(dst+(total>>3),&last,8);
    return (total>>3)+1;
}
template<unsigned mode>
static size_t write(B* dst,const B* src,size_t n,const HUF_CElt* table){
    const auto step=(n+3)/4;size_t used=6;
    const unsigned log=unsigned(*table)&255;
    auto run=log<=7?stream<8,2,false>:log==8?stream<7,2,false>:log==9?stream<6,2,false>:
             log==12?stream<4,3,false>:stream<5,3,false>;
    if constexpr(mode==3)run=stream<4,4,false>;
    if constexpr(mode==4)run=stream<6,2,true>;
    if constexpr(mode==5)run=stream<8,2,true>;
    if constexpr(mode==6)if(log>=10 && log<12)run=stream<5,1,false>;
    for(unsigned j=0;j<4;++j){
        auto size=run(dst+used,src+j*step,j==3?n-3*step:step,table+1);
        if(j<3){dst[2*j]=B(size);dst[2*j+1]=B(size>>8);}
        used+=size;
    }
    return used;
}
}
extern "C" size_t priceCount(unsigned mode,unsigned* dst,unsigned* high,const void* src,size_t n){
    using namespace hp;
    if(!n || n>131072 || *high!=255)return 0;
    switch(mode){
    case 1:return hist<4,uint16_t>(dst,high,src,n);
    case 2:return hist<8,uint16_t>(dst,high,src,n);
    case 3:return hist<4,uint16_t,1>(dst,high,src,n);
    case 4:return hist<4,uint16_t,2>(dst,high,src,n);
    case 5:return hist<4,unsigned>(dst,high,src,n);
    case 6:return hist<8,unsigned>(dst,high,src,n);
    }
    return 0;
}
extern "C" size_t priceWrite(unsigned mode,void* dst,size_t cap,const void* src,size_t n,const HUF_CElt* table,int flags){
    using namespace hp;
    const auto log=unsigned(*table)&255;
    if(n<12 || n>131072 || log<1 || log>12 || cap<(n*log+7)/8+18)return 0;
    if(mode==1)return ast_literal_bits(dst,cap,src,n,table,flags);
    switch(mode){
#define WRITE(i) case i:return write<i>(static_cast<B*>(dst),static_cast<const B*>(src),n,table)
        WRITE(2);WRITE(3);WRITE(4);WRITE(5);WRITE(6);
#undef WRITE
    }
    return 0;
}
