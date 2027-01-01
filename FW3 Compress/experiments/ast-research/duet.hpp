#pragma once
#include "relay.hpp"
namespace duet {
using relay::U;
using relay::W;
using relay::Layout;
static_assert(std::endian::native==std::endian::little);
static_assert(Layout::gap.fast[11]==11 && Layout::zero.fast[21]==21);
// Low 32 bits hold the literal residual. The two length symbols
// and the combined residual width are in their final byte positions.
constexpr W pairWord(U gap,U base){
    U x=Layout::gap.classify(gap),y=Layout::match(gap,base);
    U L=x>>8,P=y>>8;
    W low=(gap&((1u<<L)-1))|(W(base&((1u<<P)-1))<<L);
    return low|(W(uint8_t(x))<<32)|(W(uint8_t(y))<<40)|(W(L+P)<<56);
}
template<U rows,U cols>inline constexpr auto grid=[]{
    std::array<W,rows*cols> cell{};
    for(U i=0;i<rows;++i)for(U j=0;j<cols;++j)cell[i*cols+j]=pairWord(i,j);
    return cell;
}();
template<bool match>inline constexpr auto stripe=[]{
    std::array<W,256> cell{};
    for(U i=0;i<256;++i)cell[i]=match?pairWord(0,i):pairWord(i,0);
    return cell;
}();
template<U mode>inline W lengths(U gap,U base){
    if constexpr(mode==1){
        if((gap|base)<256){
            W x=stripe<false>[gap],y=stripe<true>[base];
            return x+(y&~W(UINT32_MAX))+(W(U(y))<<(x>>56));
        }
    }else if constexpr(mode==2){
        if((gap<12)&(base<22))return (W(gap)<<32)|(W(base)<<40);
    }else if constexpr(mode>=3){
        constexpr U rows=mode<5?16:32,cols=mode==3?32:mode==6?128:64;
        if(((gap>>(std::bit_width(rows)-1))|(base>>(std::bit_width(cols)-1)))==0)
            return grid<rows,cols>[gap*cols+base];
    }
    return pairWord(gap,base);
}
template<U mode,class T>inline void issue(T* t,U gap,U distance,U length){
    if constexpr(mode==0){ticket::put<23>(t,gap,distance,length);return;}
    static_assert(sizeof(*t->tokens)==8);
    W pair=lengths<mode&7>(gap,length-3);
    U a=t->a,b=t->b,c=t->c;
    U raw=distance+3,log=std::bit_width(raw)-1;
    U descriptor;
    if constexpr(mode&8){
        U rank=distance==a?1:distance==b?2:distance==c?3:raw;
        descriptor=rank>7?log*257+4:rank-1;
    }else{
        descriptor=raw>7?log*257+4:raw-1;
        if(distance==c)descriptor=2;
        if(distance==b)descriptor=1;
        if(distance==a)descriptor=0;
    }
    t->c=((distance==a)|(distance==b))?c:b;
    t->b=distance==a?b:a;
    t->a=distance;
    ++t->freq[uint8_t(pair>>32)];
    ++t->freq[64+64*(gap!=0)+uint8_t(pair>>40)];
    ++t->freq[192+32*std::min(gap,3u)+uint8_t(descriptor)];
    U k=U(pair>>56),width=descriptor>>8;
    W residual=W(_bzhi_u32(raw,width))<<k;
    W word=(pair+(W(descriptor)<<48))|U(residual);
    std::memcpy(&t->tokens[t->size++],&word,sizeof(word));
    if(k+width>32)[[unlikely]]t->high[t->extra++]=U(residual>>32);
}
}
