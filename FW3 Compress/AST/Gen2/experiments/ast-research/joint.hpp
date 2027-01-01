#pragma once
#include "tier.hpp"
// Gap symbols 33..44 carry gaps 0..11 plus the predicted rank.
// Zero gap predicts rank two, all other short gaps predict rank one.
// All original ranks remain representable through plain gap symbols.
namespace jointgap {
using U=uint32_t;
using Shape=tier::Layout<10>;
constexpr U first=Shape::gap.size,limit=12,size=first+limit;
static_assert(first==33 && size<=53 && Shape::positive.size==Shape::zero.size);
constexpr U symbol(U l,U r){return l+first*((l<limit)&(r==1u+(l==0)));}
constexpr U mg(U l){return (l!=0)+(l>=first);}
constexpr U dg(U l){return l>=first?4u:l<3?l:3u;}
constexpr U kind(U sym){return (mg(sym)<<3)|(dg(sym)+(sym==first));}
constexpr auto book=[]{
    auto b=Shape::gap;
    for(U i=0;i<limit;++i){
        if(b.bits[i] || b.base[i]!=i)throw "joint symbol needs an exact gap";
        b.base[first+i]=i;
    }
    b.size=size;
    return b;
}();
}
