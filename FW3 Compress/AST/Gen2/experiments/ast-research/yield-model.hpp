#pragma once
#include <algorithm>
#include <bit>
#include <cstdint>
#include <cstring>
#include <utility>
namespace residual {
using B=uint8_t;using U=uint32_t;using W=uint64_t;
struct Model {
    U hist[65536],count[256],total;
    void clear(){
        std::memset(hist,0,sizeof hist);std::memset(count,0,sizeof count);total=0;
    }
    void append(const B* p,U n){
        if(!n)return;
        total+=n;++count[*p];
        for(U i=1;i<n;++i){++count[p[i]];++hist[p[i-1]+256*p[i]];}
    }
    // Byte j appears exactly once as the high byte of an edge,
    // unless j starts a sampling window. Never bridge two windows.
    void edges(const B* p,U n){
        if(!n)return;
        total+=n;++count[*p];
        for(U i=1;i<n;++i){
            uint16_t v;std::memcpy(&v,p+i-1,2);++hist[v];
        }
    }
    void singles(){
        for(U i=0;i<256;++i){
            U sum=0;
            for(U j=0;j<256;++j)sum+=hist[i*256+j];
            count[i]+=sum;
        }
    }
    void sample(const B* p,U n,U windows){
        U stride=std::max(1024u,n/windows);
        for(U i=0;i<n;i+=stride)append(p+i,std::min(1024u,n-i));
    }
    // Piecewise linear log2 in units of 1/256 bit.
    static int lg(W x){
        if(!x)return 0;
        U b=unsigned(std::bit_width(x))-1;
        return int(b*256+((x<<8)>>b))-256;
    }
    static int64_t mass(U x){return int64_t(x)*lg(x);}
    template<U rule>
    U score(U w,U c)const{
        U a=count[w&255],b=count[w>>8];
        if constexpr(rule==0){
            int gain=int(std::bit_width(W(c)*total))-int(std::bit_width(W(a)*b))-1;
            return gain>0?c*gain:0;
        }else if constexpr(rule==1 || rule==2 || rule==3){
            int gain=lg(W(c)*total)-lg(W(a)*b)-(rule==1?256:rule==2?384:0);
            return gain>0?c*gain:0;
        }else if constexpr(rule==4){
            // Single-pair change to zero-order entropy. Identical-byte
            // runs can have overlapping edges, cap at half the count.
            bool same=(w&255)==(w>>8);
            if(same)c=std::min(c,a/2);
            auto diff=mass(total)-mass(total-c)+mass(c);
            diff+=same?mass(a-2*c)-mass(a):mass(a-c)+mass(b-c)-mass(a)-mass(b);
            return diff>0?U(diff):0;
        }else if constexpr(rule==5 || rule==6){
            int bits=lg(total);
            auto cost=[&](U f){return std::min(11*256,bits-lg(f));};
            int gain=cost(a)+cost(b)-cost(c)-(rule==5?256:0);
            return gain>0?c*gain:0;
        }else if constexpr(rule==7){
            int gain=int(std::bit_width(W(c)*total))-int(std::bit_width(W(a)*b));
            return gain>0?c*gain:0;
        }else return c;
    }
    template<U rule,bool cached=false>void finish(B* lookup,B* pairs)const{
        std::memset(lookup,0,65536);
        std::pair<U,U> winners[64]{};
        int unit[256],common[256],bits=lg(total);
        auto cost=[&](U f){return std::min(2816,bits-lg(f));};
        if constexpr(cached){
            static_assert(rule==5);
            for(U i=0;i<256;++i){unit[i]=cost(count[i]);common[i]=cost(i);}
        }
        auto consider=[&](U w){
            auto c=hist[w];if(c<2)return;
            U s;
            if constexpr(cached){
                int gain=unit[w&255]+unit[w>>8]-(c<256?common[c]:cost(c))-256;
                s=gain>0?c*gain:0;
            }else s=score<rule>(w,c);
            if(s<=winners[0].first)return;
            std::pop_heap(winners,winners+64,std::greater<>{});
            winners[63]={s,w};std::push_heap(winners,winners+64,std::greater<>{});
        };
#ifdef WIDE_SPREAD
        // A pair is never more frequent than either single. The
        // capped price of a single is at most 11 bits. After the
        // 1-bit penalty no occurrence can save more than 10 bits.
        if constexpr(rule==5){
            for(U i=0;i<65536;i+=8){
                auto bound=_mm256_set1_epi32(int(std::max(1u,winners[0].first/2560)));
                auto h=_mm256_loadu_si256((const __m256i*)(hist+i));
                auto better=_mm256_cmpgt_epi32(h,bound);
                U mask=_mm256_movemask_ps(_mm256_castsi256_ps(better));
                for(;mask;mask&=mask-1)consider(i+std::countr_zero(mask));
            }
        }else
#endif
        {
            for(U w=0;w<65536;++w)consider(w);
        }
        for(U i=0;i<64;++i){
            U x=winners[i].second;
            pairs[2*i]=B(x);pairs[2*i+1]=B(x>>8);
            if(winners[i].first)lookup[x]=B(i+1);
        }
    }
};
}
