#pragma once
#include "resident.hpp"
namespace ast3::resident {
// The caller supplies disjoint storage. On failure discard the whole
// output range. No source bytes are ever exposed as exclusive staging.
struct Writer:Destination{
    using Destination::Destination;
    void charge(uint64_t,uint64_t){}
};
inline size_t compress(View source,Out target,auto& pool){
    auto a=uintptr_t(source.data()),b=uintptr_t(target.data());
    if(!source.empty() && !target.empty())
        need(a<=b?source.size()<=b-a:target.size()<=a-b);
    Borrowed input{source};
    Writer dest(target);
    pack(input,dest,pool);
    need(!input.left());
    return target.size()-dest.data.size();
}
}
