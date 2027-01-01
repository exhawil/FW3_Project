// Lab-only alternative literals inside an otherwise normal Zstd parser.
// 02 00 00 is an invalid Huffman header (empty source and result).
// No implicit previous dictionary. Each literal section is independent.
extern "C" {
#include "common/huf.h"
}
namespace phrases {
constexpr size_t max=128*1024;
constexpr Byte esc=254;
constexpr size_t header=13;
struct Record {size_t sections=0,bytes=0,transformed=0,refs=0,copied=0;};
struct Work {
    std::array<uint32_t,16384> table;
    std::array<uint64_t,4096> slots;
    std::array<Byte,3*max+64> buffer;
    std::array<Byte,max+128> literals;
    HUF_CREATE_STATIC_CTABLE(ct,255);
    HUF_CREATE_STATIC_DTABLEX2(dt,HUF_TABLELOG_MAX);
    uint64_t memory[HUF_WORKSPACE_SIZE_U64];
    unsigned method=0;
    Record stats;
};
static thread_local Work w;
static unsigned word(const Byte* p){
    uint32_t v;
    std::memcpy(&v,p,4);
    if constexpr(std::endian::native!=std::endian::little)
        v=unsigned(p[0])|(unsigned(p[1])<<8)|(unsigned(p[2])<<16)|(unsigned(p[3])<<24);
    return v;
}
static void put(Byte* p,size_t n){p[0]=Byte(n);p[1]=Byte(n>>8);p[2]=Byte(n>>16);}
static size_t get(const Byte* p){return p[0]+(unsigned(p[1])<<8)+(unsigned(p[2])<<16);}
#include "bitmap.hpp"
#include "pairs.hpp"
template<int history>
static unsigned hash(const Byte* p){
    if constexpr(history==0)return (word(p)*2654435761u)>>18;
    else return ((word(p-4)>>(32-history*8))*2654435761u)>>18;
}
// Explicit references carry 12/14 distance bits and a length. For a
// context prediction, the prior position is inferred from decoded bytes.
template<int history,unsigned bits,unsigned minimum>
static size_t contract(const Byte* src,size_t n){
    std::fill(w.table.begin(),w.table.end(),0u);
    auto dst=w.buffer.data();
    const auto start=dst;
    size_t i=0;
    while(i<n){
        if(i+minimum<=n && (!history || i>=4)){
            auto& old=w.table[hash<history>(src+i)];
            const auto prev=old;old=uint32_t(i+1);
            if(prev && (history || (i+1-prev)<(1u<<bits)) &&
               word(src+prev-1)==word(src+i)){
                const size_t ref=prev-1;
                const size_t cap=history?255:minimum+(1u<<(16-bits))-1;
                size_t len=4;
                while(len<cap && i+len<n && src[ref+len]==src[i+len])++len;
                if(len>=minimum){
                    *dst++=esc;
                    if constexpr(history)*dst++=Byte(len);
                    else{
                        unsigned code=unsigned(((len-minimum)<<bits)|(i-ref));
                        *dst++=Byte(code>>8);*dst++=Byte(code);
                    }
                    i+=len;
                    continue;
                }
            }
        }
        auto b=src[i++];*dst++=b;
        if(b==esc){
            *dst++=0;
            if constexpr(!history)*dst++=0;
        }
    }
    return size_t(dst-start);
}
template<int history,unsigned bits,unsigned minimum>
static bool expand(const Byte* p,size_t count,size_t n){
    if constexpr(history)std::fill(w.table.begin(),w.table.end(),0u);
    auto out=w.literals.data();
    auto end=p+count;
    size_t i=0;
    while(p<end && i<n){
        size_t prev=0;
        if constexpr(history)if(i>=4){
            auto& entry=w.table[hash<history>(out+i)];
            prev=entry;entry=uint32_t(i+1);
        }
        Byte b=*p++;
        if(b!=esc){out[i++]=b;continue;}
        if(end-p<(history?1:2))return false;
        unsigned code=*p++;
        if constexpr(!history)code=(code<<8)|*p++;
        if(!code){out[i++]=esc;continue;}
        size_t len=history?code:minimum+(code>>bits);
        size_t distance=history?(prev?i+1-prev:0):(code&((1u<<bits)-1));
        if(!distance || distance>i || len<minimum || len>n-i)return false;
        for(size_t j=0;j<len;++j)out[i+j]=out[i+j-distance];
        i+=len;++w.stats.refs;w.stats.copied+=len;
    }
    return i==n && p==end;
}
// Keep the complete 4-byte key and its position in a single cache entry.
// Probes can be skipped freely. The decoder only needs a backward offset.
template<int stride,unsigned log,bool tiny>
static size_t sparse(const Byte* src,size_t n){
    auto table=w.slots.data();
    std::fill_n(table,1u<<log,0);
    auto dst=w.buffer.data();
    size_t i=0;
    while(i+8<=n){
        uint32_t key=word(src+i);
        auto& slot=table[(key*2654435761u)>>(32-log)];
        uint64_t hit=slot;
        slot=(uint64_t(key)<<32)|uint32_t(i+1);
        unsigned distance=unsigned(i+1)-uint32_t(hit);
        if(uint32_t(hit>>32)==key && uint32_t(hit) &&
           distance<=(tiny?255u:4095u)){
            *dst++=esc;
            if constexpr(tiny){
                *dst++=Byte(distance);
                i+=4;
            }else{
                auto diff=word(src+i+4)^word(src+i+4-distance);
                unsigned extra=std::countr_zero(diff)>>3;
                *dst++=Byte((extra<<4)|(distance>>8));
                *dst++=Byte(distance);
                i+=4+extra;
            }
        }else{
            for(unsigned j=0;j<stride;++j){
                auto b=src[i++];*dst++=b;
                if(b==esc){*dst++=0;if constexpr(!tiny)*dst++=0;}
            }
        }
    }
    while(i<n){
        auto b=src[i++];*dst++=b;
        if(b==esc){*dst++=0;if constexpr(!tiny)*dst++=0;}
    }
    return size_t(dst-w.buffer.data());
}
template<bool tiny>
static bool fastExpand(size_t count,size_t n){
    auto p=w.buffer.data();
    auto out=w.literals.data();
    const auto end=p+count;
    size_t i=0;
    while(p<end){
        auto next=static_cast<Byte*>(std::memchr(p,esc,size_t(end-p)));
        auto gap=size_t((next?next:end)-p);
        if(gap>n-i)return false;
        if(gap<=16)std::memcpy(out+i,p,16); // work buffers include padding
        else std::memcpy(out+i,p,gap);
        p+=gap;i+=gap;
        if(!next)break;
        if(end-p<(tiny?2:3))return false;
        auto code=tiny?unsigned(p[1]):unsigned(p[1])*256+p[2];
        p+=tiny?2:3;
        if(!code){
            if(i>=n)return false;
            out[i++]=esc;continue;
        }
        unsigned distance=code&4095,len=4+(code>>12);
        if(!distance || distance>i || len>8 || len>n-i)return false;
        if(distance>=8)std::memcpy(out+i,out+i-distance,8);
        else for(unsigned j=0;j<len;++j)out[i+j]=out[i+j-distance];
        i+=len;++w.stats.refs;w.stats.copied+=len;
    }
    return i==n;
}
static size_t tokenize(unsigned m,const Byte* src,size_t n){
    switch(m){
    case 1:return contract<0,12,4>(src,n);
    case 2:return contract<0,14,5>(src,n);
    case 3:return contract<0,12,5>(src,n);
    case 4:return contract<2,0,4>(src,n);
    case 5:return contract<3,0,4>(src,n);
    case 6:return contract<4,0,4>(src,n);
    case 7:std::memcpy(w.buffer.data(),src,n);return n;
    case 8:return sparse<1,12,false>(src,n);
    case 9:return sparse<2,12,false>(src,n);
    case 10:return sparse<3,12,false>(src,n);
    case 11:return sparse<4,12,false>(src,n);
    case 12:return sparse<2,10,false>(src,n);
    case 13:return sparse<1,9,true>(src,n);
    case 14:return sparse<2,9,true>(src,n);
    default:return 0;
    }
}
static bool restore(unsigned m,size_t k,size_t n){
    auto p=w.buffer.data();
    switch(m){
    case 1:return expand<0,12,4>(p,k,n);
    case 2:return expand<0,14,5>(p,k,n);
    case 3:return expand<0,12,5>(p,k,n);
    case 4:return expand<2,0,4>(p,k,n);
    case 5:return expand<3,0,4>(p,k,n);
    case 6:return expand<4,0,4>(p,k,n);
    case 7:if(k!=n)return false;std::memcpy(w.literals.data(),p,n);return true;
    case 8:case 9:case 10:case 11:case 12:return fastExpand<false>(k,n);
    case 13:case 14:return fastExpand<true>(k,n);
    default:return false;
    }
}
}
extern "C" size_t encodePhrases(void* dst,size_t cap,const void* src,size_t n){
    using namespace phrases;
    if(!w.method || n<512 || n>max || cap<=header)return 0;
    if(w.method>=17 && w.method<=24)return pairs(static_cast<Byte*>(dst),cap,static_cast<const Byte*>(src),n,w.method);
    if(w.method==15 || w.method==16)return bitmap(static_cast<Byte*>(dst),cap,static_cast<const Byte*>(src),n,w.method);
    size_t k=tokenize(w.method,static_cast<const Byte*>(src),n);
    if(k<16 || k>max)return 0;
    auto b=static_cast<Byte*>(dst);
    HUF_repeat rep=HUF_repeat_none;
    auto c=HUF_compress4X_repeat(b+header,cap-header,w.buffer.data(),k,255,11,
                               w.memory,sizeof(w.memory),w.ct,&rep,0);
    if(!c || HUF_isError(c) || c<=1 || c+header>=n)return 0;
    put(b,2);b[3]=Byte(w.method);put(b+4,n);put(b+7,k);put(b+10,c);
    return c+header;
}
extern "C" size_t decodePhrases(const void* src,size_t size,const Byte** literals,size_t* len){
    using namespace phrases;
    if(size<header)return 0;
    auto b=static_cast<const Byte*>(src);
    size_t n=get(b+4),k=get(b+7),c=get(b+10);
    if(b[3]>=17 && b[3]<=24){
        if(n<512 || n>max || c>size-header || !unpairs(b+header,n,k,c,b[3]))return 0;
        *literals=w.literals.data();*len=n;
        return c+header;
    }
    if(b[3]==15 || b[3]==16){
        if(!n || n>max || c>size-header || !unbitmap(b+header,n,k,c))return 0;
        *literals=w.literals.data();*len=n;
        return c+header;
    }
    if(n>max || k>max || k<16 || c>size-header || c<2)return 0;
    if(HUF_decompress4X_hufOnly_wksp(w.dt,w.buffer.data(),k,b+header,c,w.memory,sizeof(w.memory),0)!=k)return 0;
    if(!restore(b[3],k,n))return 0;
    ++w.stats.sections;w.stats.bytes+=n;w.stats.transformed+=k;
    *literals=w.literals.data();*len=n;
    return c+header;
}
