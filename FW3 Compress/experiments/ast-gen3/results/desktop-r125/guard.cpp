#include <cstdio>
#include <cstdlib>
#include <memory>
#include <algorithm>
#include "stripe.hpp"
#include "channel-vec.hpp"
using namespace stripe;
static void ok(bool v){if(!v)std::abort();}
template<U K>void checkTail(){
    auto p=std::make_unique<U[]>(K);
    for(U t=1;t<=43690;++t){
        U y[53],expect=0;
        for(U i=0;i<K;++i){
            U x=(i*197u+t*3217u+(t^i)*37u)%(t+1);
            p[i]=x;
            y[i]=x?std::max(1u,(256*x+t/2)/t):0;
            expect+=y[i];
        }
        ok(channel::normalize<K>(p.get(),t)==expect);
        ok(std::equal(y,y+K,p.get()));
    }
}
int main(){
    size_t intervals=0;
    for(U h=0;h<256;++h)for(U n=1;n<=256-h;++n){
        auto p=std::make_unique<uint16_t[]>(n+15);
        emit(p.get(),h,n);
        U k=0;
        for(U i=0;i<256;++i)if(rev(i,8)-h<n)ok(k<n && p[k++]==256+i);
        ok(k==n);++intervals;
    }
    std::printf("intervals=%zu\n",intervals);
    size_t values=0;
    for(U total=1;total<=43690;++total){
        for(U x=0;x<=total;x+=8){
            alignas(32) U a[8];
            U n=std::min(8u,total-x+1);
            for(U i=0;i<8;++i)a[i]=i<n?x+i:0;
            auto v=channel::normalize8(_mm256_load_si256((__m256i*)a),total);
            _mm256_store_si256((__m256i*)a,v);
            for(U i=0;i<n;++i)ok(a[i]==(x+i?std::max(1u,((x+i)*256+total/2)/total):0));
            values+=n;
        }
    }
    std::printf("normalized pairs=%zu\n",values);
    checkTail<27>();checkTail<33>();checkTail<42>();checkTail<53>();
    puts("masked arrays passed");
}
