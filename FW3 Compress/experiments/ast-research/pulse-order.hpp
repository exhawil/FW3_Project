#pragma once
#include "cmd-core.hpp"
namespace streamlab::order {
constexpr U reverse(U x){
    U y=0;
    for(U j=0;j<8;++j){y=2*y+(x&1);x>>=1;}
    return y;
}
struct Row{W word[4];};
inline constexpr auto chart=[]{
    std::array<Row,257> a{};
    for(U j=0;j<256;++j){
        U p=reverse(j);
        a[j+1]=a[j];a[j+1].word[p>>6]|=W(1)<<(p&63);
    }
    return a;
}();
// In a quarter of the final table, input positions have fixed
// low two bits. The other six bits form one contiguous interval.
struct Quarter{
    uint16_t offset[65][65];
    B positions[45760];
};
inline constexpr auto quarter=[]{
    Quarter q{};
    U cursor=0;
    for(U a=0;a<64;++a){
        W mask=0;
        for(U b=a+1;b<=64;++b){
            mask|=W(1)<<(reverse(b-1)>>2);
            q.offset[a][b]=uint16_t(cursor);
            for(U j=0;j<64;++j)if((mask>>j)&1)q.positions[cursor++]=B(j);
        }
    }
    return q;
}();
// The symmetric difference of two nested prefix sets selects the
// exact positions for one symbol, already in decoder state order.
template<U kind,class Store>inline void enumerate(U start,U n,Store store){
    if constexpr(kind&1)if(n==1){store(0,reverse(start));return;}
    U index=0;
    if constexpr(kind&4){
        #pragma unroll
        for(U j=0;j<4;++j){
            U skip=3-((j>>1)+2*(j&1));
            U a=(start+skip)>>2,b=(start+n+skip)>>2;
            if(a==b)continue;
            auto p=quarter.positions+quarter.offset[a][b];
            for(U k=0;k<b-a;++k)store(index++,j*64+p[k]);
        }
        return;
    }
    #pragma unroll
    for(U j=0;j<4;++j){
        W b=chart[start].word[j]^chart[start+n].word[j];
        if constexpr(kind&2){
            while(b){
                store(index++,j*64+std::countr_zero(b));b&=b-1;
            }
        }else{
            if(b)do{store(index++,j*64+std::countr_zero(b));b&=b-1;}while(b);
        }
    }
}
}
