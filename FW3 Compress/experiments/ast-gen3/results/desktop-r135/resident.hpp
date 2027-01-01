#pragma once
#include "stream.hpp"
namespace ast3 {
namespace resident {
struct Source {
    View data;
    uint64_t left()const{return data.size();}
    void read(Out y){
        need(y.size()<=data.size());
        if(!y.empty())std::memcpy(y.data(),data.data(),y.size());
        data=data.subspan(y.size());
    }
};
struct Borrowed:Source {
    View borrow(size_t n){
        need(n<=data.size());
        auto v=data.first(n);
        data=data.subspan(n);
        return v;
    }
};
struct Destination {
    Out data;
    uint64_t expected;
    explicit Destination(Out y):data(y),expected(y.size()){}
    void write(View x){
        need(x.size()<=data.size());
        if(!x.empty())std::memcpy(data.data(),x.data(),x.size());
        data=data.subspan(x.size());
    }
};
struct Reserved:Destination {
    using Destination::Destination;
    Out reserveGroup(size_t n){
        need(n<=data.size());
        auto slice=data.first(n);
        data=data.subspan(n);
        return slice;
    }
};
// A caller owns the immutable input and private, unpublished output
// until return. A failed restore leaves the output unspecified.
template<bool borrow=true,bool directOut=true>
Counts restore(View input,Out output,auto& pool){
    auto a=uintptr_t(input.data()),b=uintptr_t(output.data());
    if(!input.empty() && !output.empty())
        need(a<=b?input.size()<=b-a:output.size()<=a-b);
    std::conditional_t<borrow,Borrowed,Source> source{input};
    std::conditional_t<directOut,Reserved,Destination> dest(output);
    auto stats=unpack(source,dest,pool);
    need(dest.data.empty() && !source.left());
    return stats;
}
}
}
