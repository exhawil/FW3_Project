#pragma once
#include "cmd-pulse.hpp"
#include <chrono>
namespace pulsetest {
using Clock=std::chrono::steady_clock;
static Pulse table;
struct Triple{U literal,match,distance;};
static_assert(sizeof(Triple)==3*sizeof(U));
static Triple decoded[maxCmd],expected[maxCmd];
static U s,i,section;
template<U k>__declspec(noinline) U read(const B* p,U bytes){
    constexpr U flags=3694724|(k<<25);
    return table.read<flags>(p,bytes,[](U j,U l,U m,U r){decoded[j]={l,m,r};});
}
#define ARM(k) std::pair{k,&read<k>}
constexpr auto arms=std::array{ARM(0),ARM(1),ARM(2),ARM(3),ARM(5),ARM(7)};
#undef ARM
static void run(const B* p,U bytes,U n){
    constexpr U rounds=6;
    W times[arms.size()]{};
    for(U j=0;j<n;++j)expected[j]={work[j].literal,work[j].match,work[j].distance};
    for(U t=0;t<rounds;++t)for(U j=0;j<arms.size();++j){
        U k=(section+i+t+(t&1?arms.size()-1-j:j))%arms.size();
        std::memset(decoded,0xdd,sizeof(Triple)*n);
        auto start=Clock::now();
        auto count=arms[k].second(p,bytes);
        auto end=Clock::now();
        times[k]+=std::chrono::duration_cast<std::chrono::nanoseconds>(end-start).count();
        if(count!=n || std::memcmp(expected,decoded,sizeof(Triple)*n)){
            U at=0;while(at<n && !std::memcmp(expected+at,decoded+at,sizeof(Triple)))++at;
            fprintf(stderr,"mode=%u expected=%u got=%u first=%u\n",arms[k].first,n,count,at);
            if(at<n)fprintf(stderr,"expected %u %u %u actual %u %u %u\n",work[at].literal,work[at].match,
                work[at].distance,decoded[at].literal,decoded[at].match,decoded[at].distance);
            check(false);
        }
    }
    for(U k=0;k<arms.size();++k)
        printf("%u,%u,%u,%u,%d,%llu,%u\n",s,i,section,n,arms[k].first,times[k],rounds);
    ++section;
}
}
