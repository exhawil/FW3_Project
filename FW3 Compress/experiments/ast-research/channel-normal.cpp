// Exhaustive integer equivalence, including empty bins and masked tails.
#include "channel-vec.hpp"
#include <algorithm>
#include <cstdio>
#include <random>
using U=uint32_t;
static U reference(U x,U total){
    return x?std::max(1u,(x*256+total/2)/total):0;
}
template<U K>static bool histogram(U total,std::mt19937& rng){
    U a[K+2],expected[K],sum=0,remain=total;
    a[0]=a[K+1]=0xdeadbeef;
    for(U i=0;i<K;++i){
        U x=i+1==K?remain:rng()%(remain+1);
        remain-=x;a[i+1]=x;
    }
    std::shuffle(a+1,a+1+K,rng);
    for(U i=0;i<K;++i)sum+=(expected[i]=reference(a[i+1],total));
    return channel::normalize<K>(a+1,total)==sum &&
        std::equal(expected,expected+K,a+1) && a[0]==0xdeadbeef && a[K+1]==0xdeadbeef;
}
int main(){
    std::mt19937 rng(1885);
    unsigned long long count=0;
    for(U t=1;t<=43690;++t){
        for(U i=0;i<=t;i+=8){
            alignas(32) U lanes[8];
            for(U j=0;j<8;++j)lanes[j]=std::min(t,i+j);
            auto p=reinterpret_cast<__m256i*>(lanes);
            _mm256_store_si256(p,channel::normalize8(_mm256_load_si256(p),t));
            for(U j=0;j<8 && i+j<=t;++j){
                if(lanes[j]!=reference(i+j,t))return 1;
                ++count;
            }
        }
        if(!histogram<27>(t,rng)||!histogram<33>(t,rng)||
           !histogram<42>(t,rng)||!histogram<53>(t,rng))return 2;
    }
    puts("totals,pairs,histograms");
    printf("43690,%llu,%u\n",count,43690*4);
}
