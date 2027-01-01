#pragma once
#include <algorithm>
#include <bit>
#include <cstdint>
namespace channel {
using U=uint32_t;
constexpr U Max=131072/3,Mark=Max,Limit=65535-Mark;
// Estimate 16*x*log2(x). On [1,2], use the quadratic through
// the two endpoints and (1.5,0.875). The common scale cancels
// from the information gain. x=0 and x=1 both contribute zero.
constexpr int cost(U x){
    U k=std::bit_width(x|1u)-1;
    U r=x-(x?1u<<k:0u);
    return int(x*k*16+r*24+((uint64_t(r)*r*8)>>k));
}
// Compare three positive-gap histograms with their pooled model.
// The uninspected tail forms a single outcome in a partial score.
template<U bins,class Model>
inline int gain(const Model* ml,U a,U b,U c){
    static_assert(bins<=42);
    auto delta=[](U x,U y,U z){return cost(x)+cost(y)+cost(z)-cost(x+y+z);};
    int total=-delta(a,b,c);
    for(U j=0;j<bins;++j){
        U x=ml[1].count[j],y=ml[2].count[j],z=ml[3].count[j];
        total+=delta(x,y,z);
        if constexpr(bins<42){a-=x;b-=y;c-=z;}
    }
    if constexpr(bins<42)total+=delta(a,b,c);
    return total;
}
}
