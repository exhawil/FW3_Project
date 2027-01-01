// Compare the exact private parser fragment to a scalar reference under ASan.
#include <algorithm>
#include <bit>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <random>
using BYTE=uint8_t;
using U32=uint32_t;
using U64=uint64_t;
U64 MEM_readLE64(const BYTE* p){U64 v;std::memcpy(&v,p,8);return v;}
U32 MEM_read32(const BYTE* p){U32 v;std::memcpy(&v,p,4);return v;}
U32 MEM_readLE16(const BYTE* p){uint16_t v;std::memcpy(&v,p,2);return v;}
static size_t checked,changed,recovered;
template<bool initial,unsigned experiment>
bool test(const BYTE* frame,U32 at,U32 n,U32 d,U32 prior,bool tag){
    auto p=frame+at,end=p+n,first=frame;
    U32 left=prior|(tag?0x400000u:0),l=0x400000u|at;
    U32 lower=1,pos=at+1,r0=d,r1=19,r2=29,distance=0;
    U64 x=MEM_readLE64(p);
    const BYTE* start=nullptr;
    const BYTE* stop=nullptr;
    auto position=[](U32 v){return (v&0x3fffffu)+1;};
    auto extend=[&](const BYTE* q,U32 off){
        while(q<end && *q==*(q-off))++q;
        return q;
    };
    auto probe=[&]{
#include "route-recent.inc"
#include "route-fallback.inc"
        return false;
    };
    ++checked;
    bool got=probe();
    if(d>at+2)return !got;
    U32 j=2;
    while(j<n && frame[at+j]==frame[at+j-d])++j;
    if(j<6){
        if(!initial || experiment==420 || d>at+1)return !got;
        U32 k=1;
        while(k<n && frame[at+k]==frame[at+k-d])++k;
        if(k!=5)return !got;
        ++recovered;
        return got && start==p+1 && stop==p+5 && distance==d && r0==d && r1==19 && r2==29;
    }
    if(!got)return false;
    if(initial && experiment==650 && tag && j<10){
        U32 k=0;
        while(k<n && frame[at+k]==frame[prior+k])++k;
        if(k>=12){
            ++changed;
            return start==p && stop==p+k && distance==at-prior && r0==distance && r1==d && r2==19;
        }
    }
    U32 i=2;
    while(i>(initial||experiment!=650?1u:0u) && at+i>d && frame[at+i-1]==frame[at+i-1-d])--i;
    return start==p+i && stop==p+j && distance==d && r0==d && r1==19 && r2==29;
}
int main(){
    std::mt19937 rng(314159);
    for(U32 at:{0u,1u,2u,3u,7u,15u,24u,31u,47u,63u,127u})for(U32 n=12;n<=49;++n){
        auto memory=std::make_unique<BYTE[]>(at+n);
        auto p=memory.get();
        for(U32 d=1;d<=at+3;++d)for(U32 t=0;t<40;++t){
            for(U32 k=0;k<at+n;++k)p[k]=BYTE(rng()&((t%3)?255:3));
            U32 prior=at?rng()%at:0;
            bool tag=at && t%5;
            if(d<=at+2){
                for(U32 i=2;i<std::min(n,4+t%9);++i)p[at+i]=p[at+i-d];
            }
            if(tag && t%2){
                U32 length=std::min(n,10+t%7);
                for(U32 i=0;i<length;++i)p[prior+i]=p[at+i];
            }
            if(t%4==0 && d<=at+1){
                for(U32 k=1;k<=4;++k)p[at+k]=p[at+k-d];
                p[at+5]=p[at+5-d]^1;
            }
            if(!test<true,573>(p,at,n,d,prior,tag)||!test<false,420>(p,at,n,d,prior,tag)||
               !test<true,650>(p,at,n,d,prior,tag)||!test<false,650>(p,at,n,d,prior,tag)||
               !test<true,420>(p,at,n,d,prior,tag)||!test<false,573>(p,at,n,d,prior,tag))return 1;
        }
    }
    std::printf("%zu scalar comparisons, %zu longer table matches passed\n",checked,changed);
    std::printf("%zu exact four-byte fallbacks passed\n",recovered);
    return changed && recovered?0:2;
}
