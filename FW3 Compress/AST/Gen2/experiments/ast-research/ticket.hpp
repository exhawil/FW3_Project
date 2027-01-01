#pragma once
#include <array>
#include <bit>
#include <cstdint>
#include <immintrin.h>
#include "tier.hpp"
#ifdef CMD_JOINT
#include "joint.hpp"
#endif
namespace ticket {
using U=uint32_t;
// A small length maps to its symbol, residual width and residual
// together. The literal run and the match minus three have distinct
// boundaries. No dependency on the entropy coder or its tables.
template<bool match>constexpr U length(U n){
    constexpr U direct=match?32:16,delta=match?36:19;
    U code=n,width=0;
    if(n>=direct){
        U p=n-direct;
        if(p<8){width=1;code=direct+(p>>1);}
        else if(p<16){width=2;code=direct+4+((p-8)>>2);}
        else if(p<32){width=3;code=direct+6+((p-16)>>3);}
        else if(n<(match?96u:64u)){width=4;code=direct+8+((p-32)>>4);}
        else if(match && n<128){width=5;code=42;}
        else {width=std::bit_width(n)-1;code=width+delta;}
    }
    return code+(width<<8);
}
template<bool match,U log>constexpr auto table=[]{
    std::array<U,1u<<log> a{};
    for(U i=0;i<a.size();++i){
        U v=length<match>(i);
        a[i]=v|((i&((1u<<(v>>8))-1))<<16);
    }
    return a;
}();
template<bool match,U opt>inline U classify(U n){
    constexpr U log=(opt&64)?10:8;
    const auto& t=table<match,log>;
    U code;
    if constexpr(opt&128){
        U lo=t[n&(t.size()-1)],w=std::bit_width(n)-1;
        code=n<t.size()?lo:w*257+(match?36:19);
    }else if(n<t.size())return t[n];
    else{
        U w=std::bit_width(n)-1;
        code=w*257+(match?36:19);
        if constexpr(opt&32)code|=_bzhi_u32(n,w)<<16;
    }
    static_assert(!(opt&128) || !(opt&32));
    return code;
}
template<U opt,class T>inline void put(T* t,U gap,U distance,U len){
    constexpr U history=opt&3;
    U base=len-3;
    U x=0,y=0,l,m,L,P;
    if constexpr(tier::selected){
        static_assert(!(opt&32));
        using Layout=tier::Layout<tier::selected>;
        x=Layout::gap.classify(gap);y=Layout::match(gap,base);
        l=uint8_t(x);m=uint8_t(y);L=x>>8;P=y>>8;
    }else if constexpr(opt&16){
        x=classify<false,opt>(gap);y=classify<true,opt>(base);
        l=uint8_t(x);m=uint8_t(y);L=uint8_t(x>>8);P=uint8_t(y>>8);
    }else{
        l=ZSTD_LLcode(gap);m=ZSTD_MLcode(base);
        L=LL_bits[l];P=ML_bits[m];
    }
    U a=t->a,b=t->b,c=t->c;
    U raw=distance+3;
    U rank=distance==c?3:raw;
    rank=distance==b?2:rank;
    rank=distance==a?1:rank;
    if constexpr(history==0){
        if((distance!=a)&(distance!=b))t->c=b;
        if(distance!=a)t->b=a;
    }else if constexpr(history==1){
        if(rank>2)t->c=b;
        if(rank>1)t->b=a;
    }else if constexpr(history==2){
        t->c=distance==a || distance==b?c:b;
        t->b=distance==a?b:a;
    }else{
        U repeat=U(distance==a)|U(distance==b);
        t->c=repeat?c:b;
        t->b=distance==a?b:a;
    }
    t->a=distance;
    U d,width;
    if constexpr(opt&32768){
        d=width=std::bit_width(rank)-1;
    }else if constexpr(opt&4){
        // Compute the explicit-distance candidate while reading history.
        U w=std::bit_width(raw)-1;
        width=rank>7?w:0;
        d=rank>7?w+4:rank-1;
    }else{
        U w=std::bit_width(rank)-1;
        width=rank>7?w:0;
        d=rank>7?w+4:rank-1;
    }
    if constexpr((opt&8) && !(opt&32768))width=d>=7?d-4:0;
    U count=L+P+width;
#ifdef CMD_CHANNEL
    // Share the already required offset context with match lengths.
    U channel=gap<3?gap:3;
    ++t->freq[l];++t->freq[64+64*channel+m];
    ++t->freq[320+32*channel+d];
#elif defined(JOINT_KEYS)
    // Retain table indices in the spare bits of the two byte fields.
    // Use one predicate for all three symbols. Neither residual grows.
    const bool implied=(gap<jointgap::limit)&(rank==1u+(gap==0));
    l+=implied?jointgap::first:0;
    m+=implied?128:64*(gap!=0);
    d+=implied?128:32*std::min(gap,3u);
    ++t->freq[l];++t->freq[64+m];++t->freq[256+d];
#elif defined(CMD_JOINT)
    l=jointgap::symbol(l,rank);
    ++t->freq[l];++t->freq[64+64*jointgap::mg(l)+m];
    ++t->freq[256+32*jointgap::dg(l)+d];
#else
    ++t->freq[l];++t->freq[64+64*(gap!=0)+m];
    ++t->freq[192+32*(gap<3?gap:3)+d];
#endif
    U v=(opt&32)?x>>16:_bzhi_u32(gap,L);
    U w=(opt&32)?y>>16:_bzhi_u32(base,P);
    U z=(opt&32768)?rank-(1u<<d):_bzhi_u32(raw,width);
    uint64_t packed=v|(uint64_t(w)<<L)|(uint64_t(z)<<(L+P));
#if defined(ROUTE_FLAT) && ROUTE_FLAT>=2
    // Preserve the context offsets already used in the frequency bins.
    m+=64*(gap!=0);
    d+=32*std::min(gap,3u);
#endif
    t->tokens[t->size++]={U(packed),uint8_t(l),uint8_t(m),uint8_t(d),uint8_t(count)};
    if(count>32)[[unlikely]]t->high[t->extra++]=U(packed>>32);
}
}
