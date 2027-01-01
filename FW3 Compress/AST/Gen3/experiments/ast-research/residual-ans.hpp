#pragma once
// Private byte-pair rANS. Each state lives in [2^15,2^31).
// The shared 16-bit refill stream follows the initial states.
#include "duo-wide.hpp"
#include <functional>
namespace ans {
using namespace wide;
constexpr U lower=1u<<15;
struct Price {U reciprocal,bias,complement,shift,threshold;};
template<U log>struct Model{
    static_assert(log>=10 && log<=13);
    static constexpr U total=1u<<log,low=log-9,hiBytes=104,bytes=hiBytes+40*low;
    static bool normalize(const U* counts,U n,U* freq){
        U sum=0,active=0;
        for(U i=0;i<alpha;++i){
            U c=counts[i];
            freq[i]=c?std::max(1u,(c*total+n/2)/n):0;
            sum+=freq[i];active+=c!=0;
        }
        if(active<2)return false;
        // Adjust around the nearest integer. Compare marginal costs
        // using the fractional slope halfway between adjacent counts.
        if(sum!=total){
            bool remove=sum>total;
            U heap[alpha],m=0;
            for(U i=0;i<alpha;++i)if(freq[i]>U(remove))heap[m++]=i;
            auto less=[&](U i,U j){
                auto den=[&](U z){return 2*freq[z]+1-2*U(remove);};
                W a=W(counts[i])*den(j),b=W(counts[j])*den(i);
                return a==b?i>j:remove?a>b:a<b;
            };
            std::make_heap(heap,heap+m,less);
            while(sum!=total){
                if(!m)return false;
                std::pop_heap(heap,heap+m,less);
                auto i=heap[m-1];
                if(remove){--freq[i];--sum;}else{++freq[i];++sum;}
                if(remove && freq[i]==1)--m;else std::push_heap(heap,heap+m,less);
            }
        }
        return true;
    }
    // Elias-Fano on 320 nondecreasing cumulative frequencies. Store
    // every low part, including the last, and 320 unary high stops.
    static void save(B* dst,const U* f){
        std::memset(dst,0,bytes);
        U sum=0;
        for(U i=0;i<alpha;++i){
            sum+=f[i];U bit=i+(sum>>low),at=i*low;
            dst[bit>>3]|=B(1u<<(bit&7));
            U x=(sum&((1u<<low)-1))<<(at&7);
            dst[hiBytes+(at>>3)]|=B(x);
            if((at&7)+low>8)dst[hiBytes+(at>>3)+1]|=B(x>>8);
        }
    }
    static bool load(const B* src,U* f){
        U last=0,i=0;
        for(U word=0;word<hiBytes;word+=8){
            W mask;std::memcpy(&mask,src+word,8);
            for(;mask;mask&=mask-1){
                if(i>=alpha)return false;
                U bit=word*8+std::countr_zero(mask),at=i*low;
                U x=src[hiBytes+(at>>3)];
                if((at&7)+low>8)x|=U(src[hiBytes+(at>>3)+1])<<8;
                U sum=((bit-i)<<low)|((x>>(at&7))&((1u<<low)-1));
                if(sum<last || sum>total)return false;
                f[i++]=sum-last;last=sum;
            }
        }
        return i==alpha && last==total;
    }
    static Price price(U f,U base){
        U shift=f>1?std::bit_width(f-1)-1:0;
        // For f>1 the rounding error is below 1/f because the
        // numerator is below 2^31. For f=1 the high product gives
        // x-1, so add one complementary interval to the bias.
        U r=f==1?~0u:U(((W(1)<<(32+shift))+f-1)/f);
        return {r,base+(f==1?total-1:0),total-f,32+shift,f<<(31-log)};
    }
};
struct Encoder{
    uint16_t symbols[limit],words[limit];
    template<U log,U lanes,bool divide=false,bool fast=false>
    size_t write(B* dst,size_t cap,const B* v,U n,const B* lookup){
        using M=Model<log>;
        constexpr U head=9+M::bytes+lanes*4;
        if(n>limit || cap<3)return fail;
        auto raw=[&]()->size_t{
            if(cap<n+3)return fail;
            writeSize(dst,n,true);
            if(n)std::memmove(dst+3,v,n);return n+3;
        };
        if(n<head)return raw();
        U counts[alpha]{},f[alpha];
        U t=scan::group<1>(v,n,lookup,symbols,counts);
        if(!M::normalize(counts,t,f))return raw();
        Price code[alpha];U base=0;
        for(U i=0;i<alpha;++i)if(f[i]){
            code[i]=M::price(f[i],base);base+=f[i];
        }
        U x[lanes];std::fill_n(x,lanes,lower);
        U used=0;
        auto push=[&](U i){
            auto c=code[symbols[i]];
            U& z=x[i%lanes];
            if constexpr(fast){
                U spill=z>=c.threshold;
                words[limit-1-used]=uint16_t(z);used+=spill;z>>=spill<<4;
            }else if(z>=c.threshold){words[limit-1-used++]=uint16_t(z);z>>=16;}
            if constexpr(divide){
                U freq=M::total-c.complement;
                z+=(z/freq)*c.complement+c.bias-(freq==1?M::total-1:0);
            }else{
                U q=U((W(z)*c.reciprocal)>>c.shift);
                z+=q*c.complement+c.bias;
            }
        };
        U left=t;
        if constexpr(fast){
            while(left%lanes)push(--left);
            while(left){
                left-=lanes;
#if defined(__clang__) || defined(__GNUC__)
                #pragma unroll
#endif
                for(U k=lanes;k-->0;)push(left+k);
            }
        }else while(left)push(--left);
        U bytes=head+2*used;
        if(bytes>=n+3)return raw();
        if(bytes>cap)return fail;
        writeSize(dst,n,false);store24(dst+3,t);store24(dst+6,used);
        M::save(dst+9,f);
        std::memcpy(dst+9+M::bytes,x,sizeof x);
        std::memcpy(dst+head,words+limit-used,2*used);
        return bytes;
    }
};
struct Decoder{
    alignas(64) W table[1<<13];
    template<U log,U lanes,bool fast=false>
    size_t read(B* out,size_t& count,const B* p,size_t bytes,const B* dict){
        using M=Model<log>;
        constexpr U head=9+M::bytes+4*lanes;
        if(bytes<3 || (load24(p)&WIDE_MARK)!=WIDE_MARK)return fail;
        U n=(load24(p)&WIDE_LEN)>>4;
        if(n>limit)return fail;
        if(load24(p)&WIDE_RAW){
            if(bytes-3<n)return fail;
            if(n)std::memcpy(out,p+3,n);count=n;return n+3;
        }
        if(bytes<head)return fail;
        U t=load24(p+3),used=load24(p+6),f[alpha];
        if(!t || t>n || 2*t<n || used>t || head+2*used>bytes || !M::load(p+9,f))return fail;
        U base=0;
        for(U i=0;i<alpha;++i)if(f[i]){
            if(f[i]==M::total)return fail;
            U b=i<256?i:65536+dict[2*(i-256)]+256*dict[2*(i-256)+1];
            W entry=W(b)|(W(f[i])<<18)|(W(base)<<32);
            std::fill_n(table+base,f[i],entry);base+=f[i];
        }
        U x[lanes];std::memcpy(x,p+9+M::bytes,sizeof x);
        for(U z:x)if(z<lower || z>=1u<<31)return fail;
        U o=0,at=0;
        U i=0;
        if constexpr(fast){
            for(;i+lanes<=t && at+lanes<=used && o+2*lanes<=n;i+=lanes){
                U emit[lanes],val[lanes];
#if defined(__clang__) || defined(__GNUC__)
                #pragma unroll
#endif
                for(U j=0;j<lanes;++j){
                    U z=x[j],slot=z&(M::total-1);
                    W e=table[slot];
                    emit[j]=U(e);
                    val[j]=(U(e)>>18)*(z>>log)+slot-U(e>>32);
                }
#if defined(__clang__) || defined(__GNUC__)
                #pragma unroll
#endif
                for(U j=0;j<lanes;++j){
                    uint16_t word;
                    std::memcpy(&word,p+head+2*at,2);
                    U z=val[j],need=z<lower;
                    x[j]=need?(z<<16)|word:z;at+=need;
                    uint16_t b=uint16_t(emit[j]);
                    std::memcpy(out+o,&b,2);o+=1+((emit[j]>>16)&1);
                }
            }
        }
        for(;i<t;++i){
            U& z=x[i%lanes];
            U slot=z&(M::total-1);
            W e=table[slot];U freq=U(e)>>18;
            z=freq*(z>>log)+slot-U(e>>32);
            if(z<lower){
                if(at>=used)return fail;
                uint16_t word;std::memcpy(&word,p+head+2*at++,2);
                z=(z<<16)|word;
            }
            if(o>=n)return fail;
            out[o++]=B(e);
            if(e&65536){if(o>=n)return fail;out[o++]=B(e>>8);}
        }
        if(o!=n || at!=used)return fail;
        for(U z:x)if(z!=lower)return fail;
        count=n;return head+2*used;
    }
};
}
