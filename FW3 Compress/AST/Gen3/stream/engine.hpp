#pragma once
#include "plan.hpp"
#include "borrow.hpp"
#define XXH_INLINE_ALL
#include <xxhash.h>
#include <libdeflate.h>
namespace ast3 {
// A complete independent packet, including lengths and encoded checksum.
// The Duo payload includes the original checksum internally. New records
// append the original checksum before their data.
constexpr size_t header=20;
constexpr U magic=0x01334741;
inline uint64_t hash(View bytes,uint64_t seed=0){
    return XXH3_64bits_withSeed(bytes.data(),bytes.size(),seed);
}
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
inline U probe(View x){
    if(x.size()<262144 || (x.size()&4095))return false;
    auto a=x[3];if(a!=0 && a!=255)return false;
    for(unsigned i=1;i<=8;++i)if(x[((x.size()/4-1)*i/8)*4+3]!=a)return false;
    // Compare raw and green-relative changes. Variation distinguishes
    // many tiny differences from regular progressions.
    U changes=0,raw=0,wide=0,vary=0,large=0;
    for(size_t i=0;i<16;++i){
        auto p=x.data()+((x.size()-144)/16/4)*4*i;
        auto before=_mm_setzero_si128(),last=fetch(p),prev=last;prev=_mm_sub_epi8(prev,greens(prev));
        for(unsigned j=16;j<=128;j+=16){
            auto q=fetch(p+j);
            auto diff=_mm_sub_epi8(q,_mm_alignr_epi8(q,last,12));
            if(j!=16)vary+=16-std::popcount(U(_mm_movemask_epi8(_mm_cmpeq_epi8(diff,before))));
            before=diff;
            auto delta=_mm_cmpeq_epi8(diff,_mm_setzero_si128());
            auto high=_mm_subs_epu8(_mm_add_epi8(diff,_mm_set1_epi8(1)),_mm_set1_epi8(3));
            auto high3=_mm_subs_epu8(_mm_add_epi8(diff,_mm_set1_epi8(4)),_mm_set1_epi8(7));
            large+=16-std::popcount(U(_mm_movemask_epi8(_mm_cmpeq_epi8(high3,_mm_setzero_si128()))));
            wide+=16-std::popcount(U(_mm_movemask_epi8(_mm_cmpeq_epi8(high,_mm_setzero_si128()))));
            raw+=16-std::popcount(U(_mm_movemask_epi8(delta)));last=q;q=_mm_sub_epi8(q,greens(q));
            auto same=_mm_cmpeq_epi8(q,_mm_alignr_epi8(q,prev,12));
            changes+=16-std::popcount(U(_mm_movemask_epi8(same)));
            prev=q;
        }
    }
    if(raw>=896 && raw<=1344 && vary>=768){
        if(wide<=64)return 3;
        if(large<=64)return 4;
    }
    bool plain=raw<changes;
    auto count=plain?raw:changes;
    return count>=4 && count<=1344?(plain?2:1):0;
}
template<bool lift=true> inline bool forward(View x,B* out,B alpha){
    const size_t plane=x.size()/4;
    auto prev=_mm_setzero_si128(),diff=prev;
    auto constant=_mm_set1_epi8(char(alpha));
    for(size_t i=0;i<plane;i+=4){
        auto q=fetch(x.data()+i*4);
        diff=_mm_or_si128(diff,_mm_xor_si128(q,constant));
        if constexpr(lift)q=_mm_sub_epi8(q,greens(q));
        auto before=_mm_alignr_epi8(q,prev,12);prev=q;
        q=_mm_sub_epi8(q,before);
        auto v=_mm_shuffle_epi8(q,_mm_setr_epi8(0,4,8,12,1,5,9,13,2,6,10,14,-1,-1,-1,-1));
        put(out+i,_mm_extract_epi32(v,0));put(out+i+plane,_mm_extract_epi32(v,1));
        put(out+i+plane*2,_mm_extract_epi32(v,2));
    }
    return (_mm_movemask_epi8(_mm_cmpeq_epi8(diff,_mm_setzero_si128()))&0x8888)==0x8888;
}
template<bool lift=true> inline void inverse(const B* src,Out y,B alpha){
    const size_t plane=y.size()/4;
    auto prev=_mm_setzero_si128();
    for(size_t i=0;i<plane;i+=4){
        auto v=_mm_setr_epi32(load(src+i),load(src+i+plane),load(src+i+plane*2),0);
        auto q=_mm_shuffle_epi8(v,_mm_setr_epi8(0,4,8,-1,1,5,9,-1,2,6,10,-1,3,7,11,-1));
        q=_mm_add_epi8(q,_mm_slli_si128(q,4));
        q=_mm_add_epi8(q,_mm_slli_si128(q,8));
        q=_mm_add_epi8(q,prev);prev=_mm_shuffle_epi32(q,255);
        if constexpr(lift)q=_mm_add_epi8(q,greens(q));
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


// Raw two- and three-bit planes have a fixed size. Ordered exceptions
// carry a 24-bit residual offset and one full byte. Cap the list at n/64.
namespace tiny {
using diffmap::tile;
template<int bits> inline constexpr uint64_t maskBits=bits==2?0x0303030303030303ull:0x0707070707070707ull;
template<int bits> inline size_t pack(View x,B* dst){
    constexpr auto pairs=maskBits<bits>;
    alignas(32) B data[tile];
    size_t prefix=x.size()*3*bits/32;
    auto out=dst,extra=dst+prefix;
    for(size_t i=0;i<x.size();i+=tile){
        size_t n=std::min(tile,x.size()-i);
        if(!rgb::forward<false>(x.subspan(i,n),data,x[3]))return 0;
        for(size_t j=0;j<n*3/4;j+=32){
            auto v=_mm256_load_si256((const __m256i*)(data+j));
            auto hi=_mm256_subs_epu8(_mm256_add_epi8(v,_mm256_set1_epi8(bits==2?1:4)),_mm256_set1_epi8(bits==2?3:7));
            U mask=~U(_mm256_movemask_epi8(_mm256_cmpeq_epi8(hi,_mm256_setzero_si256())));
            auto p=data+j;
            auto a=_pext_u64(key(p),pairs),b=_pext_u64(key(p+8),pairs);
            auto c=_pext_u64(key(p+16),pairs),d=_pext_u64(key(p+24),pairs);
            if constexpr(bits==2)put(out,a|(b<<16)|(c<<32)|(d<<48));
            else {put(out,a|(b<<24)|(c<<48));put(out+8,U((c>>16)|(d<<8)));}
            out+=4*bits;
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
template<int bits> inline void restore(View s,Out y,B alpha){
    constexpr auto pairs=maskBits<bits>;
    alignas(32) B data[tile];
    size_t prefix=y.size()*3*bits/32;
    need(s.size()>=prefix && s.size()<=prefix+y.size()/64 && !(s.size()&3));
    auto src=s.data();auto extra=s.subspan(prefix);
    size_t next=0;
    for(size_t i=0;i<y.size();i+=tile){
        size_t n=std::min(tile,y.size()-i),offset=i*3/4;
        for(size_t j=0;j<n*3/4;j+=32){
            auto v=key(src);
            __m256i z;
            if constexpr(bits==2){
                auto d=_mm256_setr_epi64x(_pdep_u64(v,pairs),_pdep_u64(v>>16,pairs),
                    _pdep_u64(v>>32,pairs),_pdep_u64(v>>48,pairs));
                // Codes 0,1,2,3 represent 0,1,2,-1.
                z=_mm256_or_si256(d,_mm256_cmpeq_epi8(d,_mm256_set1_epi8(3)));
            }else{
                auto hi=load(src+8);
                auto d=_mm256_setr_epi64x(_pdep_u64(v,pairs),_pdep_u64(v>>24,pairs),
                    _pdep_u64((v>>48)|(uint64_t(hi)<<16),pairs),_pdep_u64(hi>>8,pairs));
                z=_mm256_sub_epi8(_mm256_xor_si256(d,_mm256_set1_epi8(4)),_mm256_set1_epi8(4));
            }
            src+=4*bits;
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

// Split packet. Flags, masks, middle-channel values and outer-channel
// values. For every 4096 source bytes reserve 12+384+1024+2048 bytes.
// Two extra eight-byte gaps cover the final overlapping gathers.
namespace strata {
using diffmap::tile;
using diffmap::expand;
struct Parts { View data; U masks,first; };
template<bool lift> inline Parts compact(View x,B* dst){
    alignas(32) B data[tile];
    auto units=x.size()/4096;
    auto flags=dst,maps=dst+12*units;
    auto values=dst+396*units,green=values+1024*units+8; // isolate both gather tails
    auto a=values,b=green;
    for(size_t i=0;i<x.size();i+=tile){
        auto n=std::min(tile,x.size()-i);
        if(!rgb::forward<lift>(x.subspan(i,n),data,x[3]))return {};
        for(size_t j=0;j<n*3/4;j+=1024){
            bool chroma=j<n/4 || j>=n/2;
            auto head=flags;flags+=4;
            auto& index=maps;
            U active=0;
            bool second=chroma;
            auto out=second?b:a;
            for(unsigned k=0;k<32;k++){
                auto p=data+j+32*k;
                auto v=_mm256_load_si256((const __m256i*)p);
                U mask=~U(_mm256_movemask_epi8(_mm256_cmpeq_epi8(v,_mm256_setzero_si256())));
                if(!mask)continue;
                active|=1u<<k;
                put(index,mask);index+=4;
                put(out,_pext_u64(key(p),expand[B(mask)]));
                put(out+std::popcount(mask&255),_pext_u64(key(p+8),expand[B(mask>>8)]));
                put(out+std::popcount(mask&65535),_pext_u64(key(p+16),expand[B(mask>>16)]));
                put(out+std::popcount(mask&16777215),_pext_u64(key(p+24),expand[mask>>24]));
                out+=std::popcount(mask);
            }
            put(head,active);
            if(second)b=out;else a=out;
        }
    }
    U used=U(maps-dst),first=U(a-values);
    auto end=b;
    auto begin=green-first;
    std::memmove(begin,values,first);
    std::memmove(begin-used,dst,used);
    return {{begin-used,size_t(end-begin)+used},used,first};
}
template<bool lift> inline void restore(View in,Out y,B alpha,U size,U first){
    alignas(32) B data[tile];
    size_t units=y.size()/4096;
    need(size>=12*units && size<=396*units && size<=in.size() && !(size&3));
    auto flags=in.first(12*units),maps=in.subspan(flags.size(),size-flags.size());
    in=in.subspan(size);
    need(first<=in.size());
    auto a=in.first(first),b=in.subspan(first);
    for(size_t i=0;i<y.size();i+=tile){
        auto n=std::min(tile,y.size()-i);auto bytes=n*3/4;
        std::memset(data,0,bytes);
        for(size_t j=0;j<bytes;j+=1024){
            auto& head=flags;
            need(head.size()>=4);auto active=load(head.data());head=head.subspan(4);
            bool chroma=j<n/4 || j>=n/2;
            auto& index=maps;
            bool second=chroma;
            auto values=second?b:a;
            while(active){
                U k=std::countr_zero(active);active&=active-1;
                auto p=data+j+32*k;
                need(index.size()>=4);auto mask=load(index.data());index=index.subspan(4);
                auto used=size_t(std::popcount(mask));
                need(used && values.size()>=used);
                auto src=values.data();
                uint64_t tail[4];
                if(values.size()<32){
                    std::memset(tail,0,32);
                    std::memcpy(tail,src,used);src=(const B*)tail;
                }
                put(p,_pdep_u64(key(src),expand[B(mask)]));
                put(p+8,_pdep_u64(key(src+std::popcount(mask&255)),expand[B(mask>>8)]));
                put(p+16,_pdep_u64(key(src+std::popcount(mask&65535)),expand[B(mask>>16)]));
                put(p+24,_pdep_u64(key(src+std::popcount(mask&16777215)),expand[mask>>24]));
                values=values.subspan(used);
            }
            if(second)b=values;else a=values;
        }
        rgb::inverse<lift>(data,y.subspan(i,n),alpha);
    }
    need(flags.empty() && maps.empty() && a.empty() && b.empty());
}
}

// Private word transform. No assumption about text validity or byte order.
namespace words {
inline unsigned choose(View x){
    if(x.size()<262144)return 0;
    U even=0,odd=0;
    for(size_t i=0;i<16;++i){
        auto off=((x.size()-64)*i/15)&~size_t(1);
        for(size_t j:{0,32}){
            auto a=_mm256_loadu_si256((const __m256i*)(x.data()+off+j));
            auto m=U(_mm256_movemask_epi8(_mm256_cmpeq_epi8(a,_mm256_setzero_si256())));
            even+=std::popcount(m&0x55555555u);odd+=std::popcount(m&0xaaaaaaaau);
        }
    }
    if(std::max(odd,even)<384 || std::min(odd,even)>128)return 0;
    return odd>=even?1:2;
}
inline __m256i fetch(const B* p){return _mm256_loadu_si256((const __m256i*)p);}
inline void write(B* p,__m256i v){_mm256_storeu_si256((__m256i*)p,v);}
inline __m256i join(__m256i a,__m256i b){return _mm256_permute4x64_epi64(_mm256_packus_epi16(a,b),0xd8);}
inline __m256i low(__m256i a,__m256i b){
    auto mask=_mm256_set1_epi16(255);
    return join(_mm256_and_si256(a,mask),_mm256_and_si256(b,mask));
}
inline __m256i high(__m256i a,__m256i b){return join(_mm256_srli_epi16(a,8),_mm256_srli_epi16(b,8));}
inline void interleave(B* p,__m256i l,__m256i h){
    auto a=_mm256_unpacklo_epi8(l,h),b=_mm256_unpackhi_epi8(l,h);
    write(p,_mm256_permute2x128_si256(a,b,0x20));write(p+32,_mm256_permute2x128_si256(a,b,0x31));
}
}
namespace fringe {
struct Budget{
    U width=0;
    bool history=false;
    bool adaptive=false;
    explicit operator bool()const{return width>0;}
};
inline bool repeated(View x){
    if(x.size()<64)return false;
    // 128 aligned 4-word keys. Table collisions may suppress a hit,
    // but only identical nonzero keys count as a repeat.
    uint64_t slots[256]{};
    for(size_t i=0;i<16;i++){
        auto p=x.data()+(((x.size()-64)*i/15)&~size_t(1));
        for(size_t k=0;k<64;k+=8){
            auto v=key(p+k);
            auto& cell=slots[(v*11400714819323198485ull)>>56];
            if(v && v==cell)return true;
            cell=v;
        }
    }
    return false;
}
template<bool flip> inline size_t fold(View x,B* dst,B* table,size_t& offset){
    constexpr unsigned limit=4;
    size_t count=x.size()/512;
    auto sidecar=table;
    auto out=dst;
    for(size_t j=0;j<count;++j){
        if(size_t(out-dst)+512>frame-count*9)return 0;
        auto p=x.data()+j*512;
        auto bits=_mm256_setzero_si256();
        for(size_t k=0;k<512;k+=64){
            auto a=words::fetch(p+k),b=words::fetch(p+k+32);
            bits=_mm256_or_si256(bits,_mm256_or_si256(a,b));
            words::write(out+k/2,flip?words::high(a,b):words::low(a,b));
        }
        if(_mm256_testz_si256(bits,_mm256_set1_epi16(short(flip?255:65280)))){
            *sidecar++=0;out+=256;continue;
        }
        unsigned z=0;
        for(unsigned k=0;k<512;k+=64){
            auto a=words::fetch(p+k),b=words::fetch(p+k+32);
            auto side=flip?words::low(a,b):words::high(a,b);
            U mask=~U(_mm256_movemask_epi8(_mm256_cmpeq_epi8(side,_mm256_setzero_si256())));
            if(!mask)continue;

            if(std::popcount(mask)+z>limit){z=255;break;}
            do{
                unsigned pos=k/2+std::countr_zero(mask);
                sidecar[2*z+1]=B(pos);sidecar[2*z+2]=p[2*pos+!flip];
                ++z;mask&=mask-1;
            }while(mask);
        }
        *sidecar++=B(z);
        if(z==255){std::memcpy(out,p,512);out+=512;}
        else sidecar+=2*z,out+=256;
    }
    auto tail=x.size()%512;
    if(size_t(out-dst)+tail>frame-count*9)return 0;
    if(tail)std::memcpy(out,x.data()+count*512,tail);
    size_t n=size_t(out-dst)+tail;
    if(n+size_t(sidecar-table)>=x.size()*7/8)return 0;
    offset=count*9-size_t(sidecar-table);
    std::memmove(table+offset,table,size_t(sidecar-table));
    return n+size_t(sidecar-table);
}
template<bool flip,bool empty=false> inline void unfold(Out y,size_t len,uint64_t expected){
    size_t count=y.size()/512,tail=y.size()%512;
    // Each 512-byte item has one count and at most four index/value pairs.
    // len >= n/2 bounds this entire scan, even with malformed counts.
    need(y.size()<=frame && len>=y.size()/2 && len<y.size());
    auto begin=y.data()+y.size()-len;
    auto aux=begin;
    size_t bulk=0;
    if constexpr(!empty)for(size_t j=0;j<count;j++){
        auto z=*aux++;
        if(z==255){++bulk;continue;}
        need(z<=4);aux+=2*z;
    }
    size_t pos=size_t(aux-begin);
    need(len==pos+tail+(bulk+count)*256);
    B table[empty?1:frame/512*9];
    std::memcpy(table,begin,pos);
    // At every step data - p equals 256 times the remaining folded
    // items. A 512-byte expansion never overwrites a future source.
    auto data=aux;
    auto saved=table;
    XXH3_state_t state;
    XXH3_64bits_reset(&state);
    constexpr size_t stride=64;
    size_t last=0;
    for(size_t j=0;j<count;j++){
        auto p=y.data()+512*j;
        unsigned z=empty?0:*saved++;
        if(z==255){
            std::memmove(p,data,512);data+=512;
        }else{
            for(size_t k=0;k<512;k+=64){
                auto q=data+k/2;
                auto a=_mm256_cvtepu8_epi16(_mm_loadu_si128((const __m128i*)q));
                auto b=_mm256_cvtepu8_epi16(_mm_loadu_si128((const __m128i*)(q+16)));
                words::write(p+k,flip?_mm256_slli_epi16(a,8):a);
                words::write(p+k+32,flip?_mm256_slli_epi16(b,8):b);
            }
            for(unsigned i=0;i<z;i++){
                need(saved[2*i+1] && (!i || saved[2*i]>saved[2*i-2]));
                p[saved[2*i]*2+!flip]=saved[2*i+1];
            }
            saved+=2*z;data+=256;
        }
        if(j+1-last==stride){
            XXH3_64bits_update(&state,y.data()+512*last,512*stride);
            last=j+1;
        }
    }
    need(saved==table+pos && data==y.data()+y.size()-tail);
    {
        XXH3_64bits_update(&state,y.data()+512*last,y.size()-512*last);
        need(XXH3_64bits_digest(&state)==expected);
    }
}
}

namespace slab {
template<size_t step>
inline size_t fold(View x,B* dst,B* flags,bool flip){
    const size_t count=x.size()/step;
    std::memset(flags,0,(count+7)/8);
    B* out=dst;
    for(size_t j=0;j<count;++j){
        auto p=x.data()+j*step;
        auto bits=_mm256_setzero_si256();
        for(size_t k=0;k<step;k+=64){
            auto a=words::fetch(p+k),b=words::fetch(p+k+32);
            auto v=_mm256_or_si256(a,b);
            bits=_mm256_or_si256(bits,v);
            words::write(out+k/2,flip?words::high(a,b):words::low(a,b));
        }
        if(_mm256_testz_si256(bits,_mm256_set1_epi16(short(flip?255:65280)))){
            flags[j/8]|=B(1u<<(j%8));out+=step/2;
        }else{
            std::memcpy(out,p,step);out+=step;
        }
    }
    auto tail=x.size()-count*step;
    if(tail)std::memcpy(out,x.data()+count*step,tail);
    return size_t(out-dst)+tail;
}
template<size_t step>
inline void unfold(Out y,size_t len,View flags,bool flip){
    const size_t count=y.size()/step;
    size_t tail=y.size()%step;
    need(flags.size()==(count+7)/8 && len>=tail);
    if(count%8)need(!(flags.back()>>(count%8)));
    size_t left=len-tail;
    if(tail)std::memmove(y.data()+count*step,y.data()+left,tail);
    auto zero=_mm256_setzero_si256();
    for(size_t j=count;j--;){
        auto p=y.data()+j*step;
        if(flags[j/8]&(1u<<(j%8))){
            need(left>=step/2 && left<=(j+1)*step);
            left-=step/2;
            need(left<=j*step);
            for(size_t k=step;k;k-=64){
                auto q=y.data()+left+(k-64)/2;
                auto a=_mm256_cvtepu8_epi16(_mm_loadu_si128((const __m128i*)q));
                auto b=_mm256_cvtepu8_epi16(_mm_loadu_si128((const __m128i*)(q+16)));
                words::write(p+k-32,flip?_mm256_slli_epi16(b,8):b);
                words::write(p+k-64,flip?_mm256_slli_epi16(a,8):a);
            }
        }else{
            need(left>=step && left<=(j+1)*step);
            left-=step;
            std::memmove(p,y.data()+left,step);
        }
    }
    need(!left);
}
}

struct Record{
    Kind kind;
    U n;
    View body;
};
inline Record read(View wire){
    need(wire.size()>=header && load(wire.data())==magic);
    auto n=load(wire.data()+4),field=load(wire.data()+8);
    U type=field>>24;
    need((type<=Short || type==DiffMap || type==Shrink || type==Past || type==PastMany || type==Strata) && n<=frame && (field&0xffffffu)==wire.size()-header && wire.size()<=header+room);
    auto body=wire.subspan(header);
    if(type==Direct){
        need(n>=131072 && n==body.size());
        return {Direct,n,body}; // verify while materializing the output
    }
    need(hash(body,(uint64_t(field)<<32)|n)==key(wire.data()+12));
    if(type==Duo)need(n>=131072 && body.size()>=11);
    else need(body.size()>=8);
    return {Kind(type),n,body};
}
inline size_t seal(Out out,Kind kind,U raw,size_t bytes){
    need(bytes<=room && out.size()>=header+bytes);
    auto p=out.data();
    U field=(U(kind)<<24)|U(bytes);
    put(p,magic);put(p+4,raw);put(p+8,field);
    put(p+12,hash(out.subspan(header,bytes),(uint64_t(field)<<32)|raw));
    return header+bytes;
}
// Keep the uncompressed bytes where Duo has already written them. The
// first 13 bytes are consumed by the end of the replacement header.
inline size_t direct(Out wire,U n,uint64_t digest){
    put(wire.data(),magic);
    put(wire.data()+4,n);put(wire.data()+8,(U(Direct)<<24)|n);
    put(wire.data()+12,digest^hash(wire.first(12)));
    return header+n;
}
inline uint64_t materialize(View x,Out y){
    need(x.size()==y.size() && x.size()>=131072);
#if defined(__AVX2__) || defined(_M_AVX2)
    // Keep the XXH3 stripe boundaries independent of the destination
    // alignment. Only stream entire cache lines and fence before publish.
    static_assert(XXH_STRIPE_LEN==64 && sizeof(XXH3_kSecret)==192 && XXH_SECRET_CONSUME_RATE==8);
    const auto n=x.size();
    const auto* p=x.data();auto* q=y.data();
    const auto* secret=XXH3_kSecret;
    alignas(64) xxh_u64 acc[XXH_ACC_NB]=XXH3_INIT_ACC;
    size_t shift=(-uintptr_t(q))&63;
    if(shift)std::memcpy(q,p,shift);
    size_t at=0,copied=shift;
    for(;n-at>1024;at+=1024){
        if(n-at>=5120)_mm_prefetch((const char*)(p+at+4096),_MM_HINT_T0);
        XXH3_accumulate(acc,p+at,secret,16);
        XXH3_scrambleAcc(acc,secret+128);
        if(n-copied>=1024){
            for(size_t b=0;b<1024;b+=64){
                auto src=(const __m256i*)(p+copied+b);
                auto dst=(__m256i*)(q+copied+b);
                _mm256_stream_si256(dst,_mm256_loadu_si256(src));
                _mm256_stream_si256(dst+1,_mm256_loadu_si256(src+1));
            }
            copied+=1024;
        }
    }
    if(copied<n)std::memcpy(q+copied,p+copied,n-copied);
    XXH3_accumulate(acc,p+at,secret,(n-at-1)/64);
    XXH3_accumulate_512(acc,p+n-64,secret+128-XXH_SECRET_LASTACC_START);
    _mm_sfence();
    return XXH3_finalizeLong_64b(acc,secret,n);
#else
    std::memcpy(y.data(),x.data(),x.size());
    return hash(x);
#endif
}
inline void expand(View seed,Out y){
    need(!seed.empty() && seed.size()<=65536 && seed.size()<=y.size()/2);
    if(seed.size()==1){std::memset(y.data(),seed[0],y.size());return;}
    std::memcpy(y.data(),seed.data(),seed.size());
    for(size_t i=seed.size();i<y.size();i*=2)
        std::memcpy(y.data()+i,y.data(),std::min(i,y.size()-i));
}
inline void ramp(Out y,U a,U d){
    need(y.size()>=64 && !(y.size()%4));
    size_t i=0;
#if defined(__AVX2__) || defined(_M_AVX2)
    auto step=_mm256_set1_epi32(int(8*d));
    auto next=_mm256_add_epi32(_mm256_set1_epi32(int(a)),
        _mm256_mullo_epi32(_mm256_set1_epi32(int(d)),_mm256_setr_epi32(0,1,2,3,4,5,6,7)));
    for(;i+32<=y.size();i+=32){
        _mm256_storeu_si256((__m256i*)(y.data()+i),next);
        next=_mm256_add_epi32(next,step);
    }
    a+=U(i/4)*d;
#endif
    for(;i<y.size();i+=4,a+=d)put(y.data()+i,a);
}
inline void slide(Out y,size_t start,size_t distance,size_t len){
    need(distance && distance<=start && start<=y.size() && len<=y.size()-start);
    while(len){
        size_t n=std::min(distance,len);
        std::memcpy(y.data()+start,y.data()+start-distance,n);
        len-=n;start+=n;distance+=n;
    }
}
inline Links parseLinks(View wire,size_t n){
    need(wire.size()>=header+35 && n<=frame && load(wire.data()+4)==n);
    Links links;
    if(wire[11]==Linked || wire[11]==Past)links.count=1;
    else{
        need(wire[11]==Bundle || wire[11]==PastMany);
        links.count=load(wire.last(4).data());
        need(links.count>=2 && links.count<=Links::limit);
    }
    need(wire.size()>=header+11+links.trailer());
    auto p=wire.last(links.trailer()).data();
    links.check=key(p);p+=8;
    for(U i=0;i<links.count;++i,p+=16){
        auto& b=links.spans[i];
        b={load(p),load(p+4),load(p+8),load(p+12)};
        links.length+=b.length;
    }
    links.validate(n);
    return links;
}
// Keep the largest gap in place. Move the gaps on each side toward
// it during compaction and away from it when opening the holes again.
struct Gaps {
    struct Range{U original,packed,len;};
    std::array<Range,Links::limit+1> r;
    U count,pivot=0,offset=0;
    Gaps(const Links& links,U n):count(links.count+1){
        U pos=0,packed=0;
        for(U i=0;i<count;++i){
            U end=i==links.count?n:links.spans[i].dst;
            r[i]={pos,packed,end-pos};
            if(r[i].len>r[pivot].len)pivot=i;
            packed+=end-pos;
            if(i<links.count)pos=end+links.spans[i].length;
        }
        offset=r[pivot].original-r[pivot].packed;
    }
    void shift(B* data,bool opening)const{
        auto move=[&](U i){
            auto [from,to,n]=r[i];
            if(!n)return;
            to+=offset;
            if(opening)std::swap(from,to);
            std::memmove(data+to,data+from,n);
        };
        if(opening){
            for(U i=0;i<pivot;++i)move(i);
            for(U i=count-1;i>pivot;--i)move(i);
        }else{
            for(U i=pivot;i>0;--i)move(i-1);
            for(U i=pivot+1;i<count;++i)move(i);
        }
    }
};
template<class Base>
struct Engine{
    Base base;
    Scout scout;
    std::unique_ptr<B[]> residualBytes;
    PagePlan map;
    std::vector<B> temp;
    explicit Engine(auto& backend):base(backend){}
    size_t compress(View x,Out y,Out writable){
        if constexpr(requires {base.pack(x,y,writable);})return base.pack(x,y,writable);
        else return base.pack(x,y);
    }
    size_t link(View x,Out wire,const Links& links,Out disposable={},bool past=false){
        need(wire.size()>=header+room);
        links.validate(x.size());
        const auto digest=hash(x);
        const auto left=x.size()-links.length;
        Gaps gaps(links,U(x.size()));
        View residual;
        if(!disposable.empty()){
            need(disposable.data()==x.data() && disposable.size()==x.size());
            gaps.shift(disposable.data(),false);
            residual=disposable.subspan(gaps.offset,left);
        }else{
            if(!residualBytes)residualBytes=std::make_unique_for_overwrite<B[]>(frame);
            auto gap=residualBytes.get();
            for(U i=0;i<gaps.count;++i){
                auto [from,to,n]=gaps.r[i];
                if(n)std::memcpy(gap+to,x.data()+from,n);
            }
            residual={gap,left};
        }
        auto writable=disposable.empty()?Out{}:disposable.subspan(gaps.offset,left);
        size_t z=compress(residual,wire.subspan(header,room),writable);
        need(z<=room-links.trailer());
        auto p=wire.data()+header+z;
        put(p,digest);p+=8;
        for(U i=0;i<links.count;++i,p+=16){
            auto b=links.spans[i];
            put(p,b.back);put(p+4,b.src);put(p+8,b.dst);put(p+12,b.length);
        }
        if(links.count>1)put(p,links.count);
        return seal(wire,past?(links.count>1?PastMany:Past):(links.count>1?Bundle:Linked),U(x.size()),links.trailer()+z);
    }
    void residual(View wire,Out y,const Links& links){
        auto [kind,n,s]=read(wire);
        need((kind==Linked || kind==Bundle || pastKind(kind)) && n==y.size());
        Gaps gaps(links,n);
        base.unpack(s.first(s.size()-links.trailer()),y.subspan(gaps.offset,n-links.length));
        gaps.shift(y.data(),true);
    }
    size_t encode(View x,Out wire,Plan p,bool pages,size_t* skip=nullptr,Out writable={},bool defer=false,Out predicted={},const B** landed=nullptr){
        if(skip)*skip=0;
        need(x.size()<=frame && wire.size()>=header+room);
        auto out=wire.subspan(header,room);
        U n=U(x.size());
        auto finish=[&](Kind k,size_t z){return seal(wire,k,n,z);};
        if(confirm(x,p)){
            put(out.data(),hash(x));
            if(p.kind==Cycle){
                std::memcpy(out.data()+8,x.data(),p.param);
                return finish(Cycle,p.param+8);
            }
            put(out.data()+8,load(x.data()));put(out.data()+12,p.param);
            return finish(Linear,16);
        }
        if(p.kind==Cycle){
            // Predictor is the already decoded byte one period behind.
            // Losing a speculative anchor can only force a fallback.
            const size_t d=p.param;
            size_t pos=12+d,cap=n/32;
            if(pos+5<=cap){
                for(size_t at=d;at<n && pos<=cap;){
                    size_t stop=std::min<size_t>(at+1024,n);
                    if(std::memcmp(x.data()+at,x.data()+at-d,stop-at)){
                        for(size_t i=at;i<stop && pos<=cap;++i)if(x[i]!=x[i-d]){
                            put(out.data()+pos,U(i));out[pos+4]=x[i];pos+=5;
                        }
                    }
                    at=stop;
                }
                if(pos<=cap){
                    put(out.data(),hash(x));put(out.data()+8,p.param);
                    std::memcpy(out.data()+12,x.data(),d);
                    return finish(Repair,pos);
                }
            }
        }
        if(pages && p.inspect && x.size()>=page*2 && map.plan(x)){
            auto prefix=13+map.used*6;
            bool direct=weight(x)<=4*n;
            if(!direct && temp.empty())temp.resize(frame+room);
            B* literals=direct?out.data()+prefix:temp.data();
            size_t taken=0,pos=0;
            put(out.data(),hash(x));put(out.data()+8,U(map.used));
            auto table=out.data()+13;
            for(size_t i=0;i<map.used;++i){
                auto [start,from,count]=map.edits[i];
                put(table+6*i,start);put(table+6*i+2,from);put(table+6*i+4,count);
                size_t gap=start*page-pos;
                std::memcpy(literals+taken,x.data()+pos,gap);
                taken+=gap;pos=(start+count)*page;
            }
            std::memcpy(literals+taken,x.data()+pos,n-pos);taken+=n-pos;
            need(taken==n-map.removed);
            if(direct){out[12]=0;return finish(Pages,prefix+taken);}
            size_t z=taken>=131072?base.pack({temp.data(),taken},{temp.data()+frame,room}):0;
            bool compact=z && z<taken;
            out[12]=compact;
            auto size=compact?z:taken;
            need(size+prefix<=room);
            std::memcpy(out.data()+prefix,temp.data()+(compact?frame:0),size);
            return finish(Pages,prefix+size);
        }
        if(base.api.word){
            if(auto phase=words::choose(x)){
                constexpr U mode=3;
                if(!residualBytes)residualBytes=std::make_unique_for_overwrite<B[]>(frame);
                auto scratch=residualBytes.get();
                if(base.api.fringe && fringe::repeated(x)){
                    size_t offset=0;
                    auto digest=hash(x);
                    auto dst=scratch+9*(n/512);
                    size_t len=phase==2?fringe::fold<true>(x,dst,scratch,offset):fringe::fold<false>(x,dst,scratch,offset);
                    if(len){
                        // Raw slots add 256 and exceptions add two to this lower bound.
                        bool empty=len==257*(n/512)+n%512;
                        if(empty){len-=n/512;offset+=n/512;}
                        size_t z=base.pack({scratch+offset,len},out);
                        if(z && z+13<n){
                            auto meta=out.data()+z;
                            put(meta,digest);put(meta+8,U(len));meta[12]=B(6+empty+8*(phase==2));
                            return finish(Shrink,z+13);
                        }
                    }
                }else{
                auto count=(n/(64u<<mode)+7)/8;
                B flags[frame/512/8];
                auto compact=slab::fold<512>;
                auto len=compact(x,scratch,flags,phase==2);
                if(len+count<n*7/8){
                    auto z=base.pack({scratch,len},out);
                    if(z && z+count+13<n){
                        std::memcpy(out.data()+z,flags,count);
                        auto meta=out.data()+z+count;
                        put(meta,hash(x));put(meta+8,U(len));meta[12]=B(mode+8*(phase==2));
                        return finish(Shrink,z+count+13);
                    }
                }
                }
            }
        }
        auto signal=base.api.strata && base.api.predict?rgb::probe(x):0;
        if(signal){
            if(signal>=3){
                if(auto z=signal==3?tiny::pack<2>(x,out.data()):tiny::pack<3>(x,out.data())){
                    put(out.data()+z,hash(x));std::memset(out.data()+z+8,0,12);
                    out[z+20]=B(signal);out[z+21]=x[3];return finish(Strata,z+22);
                }
                signal=2;
            }
            if(!residualBytes)residualBytes=std::make_unique_for_overwrite<B[]>(frame);
            auto scratch=residualBytes.get();
            U mode=signal;
            auto r=mode==1?strata::compact<true>(x,scratch):strata::compact<false>(x,scratch);
            if(auto len=r.data.size()){
                size_t z=len;
                bool use=len>=(32768);
                if(use)z=base.pack(r.data,out);
                if(z>=len){use=false;z=len;std::memcpy(out.data(),r.data.data(),len);}
                need(z && z+22<n);
                put(out.data()+z,hash(x));put(out.data()+z+8,U(use?len:0));
                put(out.data()+z+12,r.masks);put(out.data()+z+16,r.first);
                out[z+20]=B(mode);out[z+21]=x[3];return finish(Strata,z+22);
            }
        }else if(!base.api.strata && base.api.predict && rgb::eligible(x)){
            // Output upper bound per 4096 bytes is 3468 plus eight bytes
            // of scratch slack. The encoder always receives the full room.
            if(!residualBytes)residualBytes=std::make_unique_for_overwrite<B[]>(frame);
            auto scratch=residualBytes.get();
            if(auto len=diffmap::compact(x,scratch)){
                size_t z=len;
                bool use=len>=131072;
                if(use)z=base.pack({scratch,len},out);
                if(z>=len){use=false;z=len;std::memcpy(out.data(),scratch,len);}
                need(z && z+13<n);
                put(out.data()+z,hash(x));put(out.data()+z+8,U(use?len:0));
                out[z+12]=x[3];return finish(DiffMap,z+13);
            }
        }
        if(n>=131072){
            size_t z=0;
            if(defer){
                need(skip && writable.empty());
                z=base.pack(x,out,writable,true,predicted,landed);
            }else z=compress(x,out,writable);
            if(skip && z==n+13 && out[0]==151 && load(out.data()+9)==139){
                *skip=13;
                return direct(wire.subspan(13),n,key(out.data()+1));
            }
            if(z)return finish(Duo,z);
        }
        put(out.data(),hash(x));
        if(n>=96 && n<131072){
            auto codec=libdeflate_alloc_compressor(4);
            if(codec){
                auto z=libdeflate_deflate_compress(codec,x.data(),n,out.data()+8,n-1);
                libdeflate_free_compressor(codec);
                if(z)return finish(Short,z+8);
            }
        }
        if(n)std::memcpy(out.data()+8,x.data(),n);
        return finish(Raw,n+8);
    }
    void decode(View wire,Out y){
        auto [kind,n,s]=read(wire);
        need(n==y.size());
        if(kind==Direct){
            auto expected=key(wire.data()+12)^hash(wire.first(12));
            need(materialize(s,y)==expected);return;
        }
        if(kind==Duo){base.unpack(s,y);return;}
        if(kind==Shrink){
            need(n>=262144 && s.size()>=24 && s.size()<n);
            auto meta=s.last(13);s=s.first(s.size()-13);
            U len=load(meta.data()+8),mode=meta[12]&7;
            if(mode==7){
                need(meta[12]<16 && len==256*(n/512)+n%512);
                base.unpack(s,y.last(len));
                if(meta[12]&8)fringe::unfold<true,true>(y,len,key(meta.data()));
                else fringe::unfold<false,true>(y,len,key(meta.data()));
                return;
            }
            if(mode==6){
                need(meta[12]<16 && len>=n/2 && len<n*7/8);
                base.unpack(s,y.last(len));
                if(meta[12]&8)fringe::unfold<true>(y,len,key(meta.data()));
                else fringe::unfold<false>(y,len,key(meta.data()));
                return;
            }
            need(meta[12]<16 && mode==3 && len>=n/2 && len<n);
            auto count=(n/(64u<<mode)+7)/8;
            need(s.size()>=count+11);
            auto flags=s.last(count);
            base.unpack(s.first(s.size()-count),y.first(len));
            size_t folded=0;
            for(auto bits:flags)folded+=std::popcount(U(bits));
            need(len+folded*256==n);
            auto expand=slab::unfold<512>;
            expand(y,len,flags,(meta[12]&8)!=0);
            need(hash(y)==key(meta.data()));return;
        }
        if(kind==Strata){
            need(n>=262144 && !(n&4095) && s.size()>=26 && s.size()<n);
            auto meta=s.last(22);auto sz=load(meta.data()+8);auto alpha=meta[21];
            auto masks=load(meta.data()+12),first=load(meta.data()+16);
            auto mode=meta[20];
            need((alpha==0 || alpha==255) && mode>=1 && mode<=4);
            s=s.first(s.size()-22);
            if(mode>=3){
                need(!masks && !first && !sz);
                if(mode==3)tiny::restore<2>(s,y,alpha);else tiny::restore<3>(s,y,alpha);
                need(hash(y)==key(meta.data()));return;
            }
            size_t limit=3468*(n/4096);
            if(sz){
                need(sz>=32768 && sz<=limit && s.size()>=11 && s.size()<sz);
                if(!residualBytes)residualBytes=std::make_unique_for_overwrite<B[]>(frame);
                base.unpack(s,{residualBytes.get(),sz});
                s={residualBytes.get(),sz};
            }else need(s.size()<=limit);
            if(mode==1)strata::restore<true>(s,y,alpha,masks,first);
            else strata::restore<false>(s,y,alpha,masks,first);
            need(hash(y)==key(meta.data()));return;
        }
        if(kind==DiffMap){
            need(n>=262144 && !(n&4095) && s.size()>=17 && s.size()<n);
            auto meta=s.last(13);auto sz=load(meta.data()+8);auto alpha=meta[12];
            need(alpha==0 || alpha==255);
            s=s.first(s.size()-13);
            size_t limit=3468*(n/4096);
            if(sz){
                need(sz>=131072 && sz<=limit && s.size()>=11 && s.size()<sz);
                if(!residualBytes)residualBytes=std::make_unique_for_overwrite<B[]>(frame);
                base.unpack(s,{residualBytes.get(),sz});
                s={residualBytes.get(),sz};
            }else need(s.size()<=limit);
            diffmap::restore(s,y,alpha);need(hash(y)==key(meta.data()));return;
        }
        const auto original=key(s.data());
        s=s.subspan(8);
        switch(kind){
        case Short:{
            need(n>=96 && n<131072 && !s.empty() && s.size()<n);
            auto reader=libdeflate_alloc_decompressor();
            if(!reader)throw std::bad_alloc();
            size_t consumed=0;
            auto rc=libdeflate_deflate_decompress_ex(reader,s.data(),s.size(),y.data(),n,&consumed,nullptr);
            libdeflate_free_decompressor(reader);
            need(rc==LIBDEFLATE_SUCCESS && consumed==s.size());
            break;
        }
        case Raw:
            need(s.size()==n);
            if(n)std::memcpy(y.data(),s.data(),n);
            break;
        case Cycle:expand(s,y);break;
        case Linear:
            need(s.size()==8);
            ramp(y,load(s.data()),load(s.data()+4));break;
        case Repair:{
            need(s.size()>=4);
            size_t step=load(s.data());s=s.subspan(4);
            need(step && step<=65536 && step<=n/2 && step<s.size() && (s.size()-step)%5==0);
            std::memcpy(y.data(),s.data(),step);s=s.subspan(step);
            size_t pos=step;
            while(!s.empty()){
                size_t ix=load(s.data());need(ix>=pos && ix<n);
                slide(y,pos,step,ix-pos);
                y[ix]=s[4];pos=ix+1;s=s.subspan(5);
            }
            slide(y,pos,step,n-pos);break;
        }
        case Pages:{
            need(s.size()>=5);
            auto k=load(s.data());B method=s[4];
            need(k && k<=n/page && method<=1 && s.size()>=5+6*k);
            auto data=s.subspan(5+6*k);
            size_t pos=0,removed=0;
            for(size_t i=0;i<k;++i){
                auto q=s.data()+5+6*i;
                auto& e=map.edits[i];
                e={get<uint16_t>(q),get<uint16_t>(q+2),get<uint16_t>(q+4)};
                need(e.first>=pos && e.from<e.first && e.count && e.first+e.count<=n/page);
                pos=e.first+e.count;removed+=page*e.count;
            }
            size_t left=n-removed;
            if(method){
                need(left>=131072 && data.size()>=11 && data.size()<left);
                if(temp.empty())temp.resize(frame+room);
                base.unpack(data,{temp.data(),left});
                data={temp.data(),left};
            }
            need(data.size()==left);
            pos=0;
            for(size_t i=0;i<k;++i){
                auto [start,from,count]=map.edits[i];
                auto gap=start*page-pos;
                need(data.size()>=gap);
                std::memcpy(y.data()+pos,data.data(),gap);
                data=data.subspan(gap);
                slide(y,page*start,page*(start-from),page*count);
                pos=page*(start+count);
            }
            need(data.size()==n-pos);
            std::memcpy(y.data()+pos,data.data(),data.size());break;
        }
        default:need(false);
        }
        need(hash(y)==original);
    }
};
}
