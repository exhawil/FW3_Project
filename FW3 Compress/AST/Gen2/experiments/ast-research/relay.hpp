#pragma once
#include "ticket.hpp"
namespace relay {
using U=uint32_t;
using W=uint64_t;
using Layout=tier::Layout<10>;
// Precompute the two model row bases and the literal residual.
// The low 16 bits remain the original length code and width.
template<bool gap>inline constexpr auto cells=[]{
    std::array<U,256> table{};
    for(U i=0;i<256;++i){
        U sym=gap?Layout::gap.classify(i):Layout::match(0,i);
        U bits=i&((1u<<(sym>>8))-1);
        U rows=gap?((i!=0)?64u:0u)+std::min(i,3u)*256u:0;
        table[i]=sym+(bits<<16)+(rows<<22);
    }
    return table;
}();
template<bool gap>inline U longCode(U n){
    U width=std::bit_width(n)-1;
    U symbol=width*257+(gap?Layout::gap.size:Layout::zero.size)-17;
    return symbol;
}
template<U mode,class T>inline void send(T* t,U gap,U distance,U length){
    static_assert(tier::selected==10);
    if constexpr(!mode){ticket::put<23>(t,gap,distance,length);return;}
    const U base=length-3;
    U a=t->a,b=t->b,c=t->c;
    U raw=distance+3,log=std::bit_width(raw)-1;
    U width,d;
    if constexpr(mode&1){
        U descriptor=raw>7?log*257+4:raw-1;
        if(distance==c)descriptor=2;
        if(distance==b)descriptor=1;
        if(distance==a)descriptor=0;
        d=uint8_t(descriptor);width=descriptor>>8;
    }else{
        U rank=distance==a?1:distance==b?2:distance==c?3:raw;
        d=rank>7?log+4:rank-1;
        width=rank>7?log:0;
    }
    t->c=((distance==a)|(distance==b))?c:b;
    t->b=distance==a?b:a;
    t->a=distance;
    U l,m,k,low,r1,r2;
    auto generic=[&]{
        U x=Layout::gap.classify(gap),y=Layout::match(gap,base);
        l=uint8_t(x);m=uint8_t(y);
        U L=x>>8,P=y>>8;
        k=L+P;
        low=_bzhi_u32(gap,L)|(_bzhi_u32(base,P)<<L);
        r1=64*(gap!=0);r2=32*std::min(gap,3u);
    };
    if constexpr(mode&2){
        if((gap|base)<256){
            U x=cells<true>[gap],y=cells<false>[base];
            l=uint8_t(x);m=uint8_t(y);
            U L=uint8_t(x>>8);
            k=L+(uint8_t(y>>8));
            low=((x>>16)&127)|((y>>16)<<L);
            r1=(x>>22)&64;r2=(x>>25)&96;
        }else generic();
    }else if constexpr(mode&4){
        U x,y;
        if((gap|base)<256){x=Layout::gap.fast[gap];y=Layout::zero.fast[base];}
        else{x=gap>=256?longCode<true>(gap):Layout::gap.fast[gap];
             y=base>=256?longCode<false>(base):Layout::zero.fast[base];}
        l=uint8_t(x);m=uint8_t(y);
        U L=x>>8,P=y>>8;
        k=L+P;low=_bzhi_u32(gap,L)|(_bzhi_u32(base,P)<<L);
        r1=64*(gap!=0);r2=32*std::min(gap,3u);
    }else generic();
    if constexpr(!(mode&8)){
        ++t->freq[l];++t->freq[64+r1+m];++t->freq[192+r2+d];
    }
    W payload=W(low)|(W(_bzhi_u32(raw,width))<<k);
    U count=k+width;
    t->tokens[t->size++]={U(payload),uint8_t(l),uint8_t(m),uint8_t(d),uint8_t(count)};
    if(count>32)[[unlikely]]t->high[t->extra++]=U(payload>>32);
}
template<class T>inline void count(T* t){
    for(U i=0;i<t->size;++i){
        auto s=t->tokens[i];
        ++t->freq[s.l];++t->freq[64+64*(s.l!=0)+s.m];++t->freq[192+32*std::min(U(s.l),3u)+s.d];
    }
}
}
