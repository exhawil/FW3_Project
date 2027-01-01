#pragma once
#include <bit>
#include <cstdint>
namespace ladder {
using U=uint32_t;
inline constexpr U sizes[]={33,42,42,27,27,27,27};
// Fixed per-position orders from the even frame histogram in 1707.
// The decoder has the same constant data. No external dictionary.
inline constexpr char orders[7][43]={
    "753332221111111111111000000000000",
    "011445344423331222121222122222111100000000",
    "012465344233312221111111122111110000000000",
    "041000011344455553333221000",
    "600000001122222222222211000",
    "600000000112222222211110000",
    "511000012234444433333321000"
};
static_assert([]{
    for(U j=0;j<7;++j){
        for(U i=0;i<sizes[j];++i)if(orders[j][i]<'0'||orders[j][i]>'7')return false;
        if(orders[j][sizes[j]])return false;
    }
    return true;
}());
template<U mode>inline U order(U j,U i,U prev){
    U fixed=orders[j][i]-'0';
    constexpr U kind=mode/2;
    if constexpr(!kind)return 0;
    if constexpr(kind==1)return fixed;
    if constexpr(kind==2)return fixed>0?fixed-1:0;
    if constexpr(kind==3)return fixed>2?2:fixed;
    if constexpr(kind==4)return fixed>1?fixed:0;
    U adjacent=std::bit_width(prev+1)-1;
    if constexpr(kind==5)return adjacent;
    if constexpr(kind==6)return (fixed+adjacent)/2;
    return (fixed*2+adjacent+1)/3;
}
template<U mode>inline U encode(U f,U k){return f+(1u<<k);}
template<U mode,class Stack>inline void write(Stack& dst,const U* freq,U j){
    for(U i=mode&1;i<sizes[j];++i){
        U k=order<mode>(j,i,i+1<sizes[j]?freq[i+1]:0);
        U x=encode<mode>(freq[i],k);
        dst.push(x,2*std::bit_width(x)-1-k);
    }
}
template<U mode,class Source>inline bool read(Source& src,U* freq,U j){
    U left=256,prev=0;
    for(U i=sizes[j];i-->(mode&1);){
        U k=order<mode>(j,i,prev);
        auto top=src.top();
        U zeros=std::countl_zero(top),n=2*zeros+1+k;
        if(zeros>8 || n>src.bits)return false;
        U value=U(top>>(64-n))-(1u<<k);
        if(value>left)return false;
        freq[i]=value;left-=value;prev=value;src.bits-=n;
    }
    if constexpr(mode&1){freq[0]=left;return true;}
    return !left;
}
}
