#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <vector>
#include <immintrin.h>
using U32=uint32_t;
#define WALK_FIXED 800
#include "reach-lab.hpp"
int main(){
    U32 seed=0x196608u;
    std::vector<U32> table;
    size_t checks=0,expanded=0,samples=0;
    auto next=[&]{seed=1664525u*seed+1013904223u;return seed;};
    for(unsigned pass=0;pass<5;++pass)for(unsigned id=800;id<=823;++id){
        if(pass==0)std::vector<U32>().swap(table);
        for(auto& v:table)v=next();
        reach::start(table,id);
        auto active=size_t(1)<<reach::level;
        if(active>table.size())return 1;
        for(size_t i=0;i<active;++i)if(table[i])return 2;
        unsigned idx=id-800;
        unsigned lower[]={2,4,8,16,0,0,0,0,4,8,4,8,1,1,1,1,2,2,2,2,3,3,3,3};
        unsigned upper[]={32,32,32,32,8,12,16,20,16,16,20,20,22,24,26,28,22,24,26,28,22,24,26,28};
        for(size_t pos=0;pos<(4u<<20);){
            unsigned expected=16+(pos>=lower[idx]*131072u)+(pos>=upper[idx]*131072u);
            if(reach::target(id,pos)!=expected)return 3;
            ++samples;
            if(reach::level<expected){
                for(size_t i=0;i<active;++i)table[i]=next();
                auto copy=table;
                reach::expand(table);
                ++expanded;
                if(reach::level!=expected || table.size()<2*active)return 4;
                for(size_t i=0;i<table.size();++i){
                    if(table[i]!=copy[i<2*active?i/2:i])return 5;
                    ++checks;
                }
                active*=2;
            }
            pos+=pass==0?131072:1+(next()%131072);
        }
    }
#if defined(__AVX2__) || defined(_M_AVX2)
    unsigned avx=1;
#else
    unsigned avx=0;
#endif
    printf("%u,%zu,%zu,%zu\n",avx,expanded,checks,samples);
    return 0;
}
