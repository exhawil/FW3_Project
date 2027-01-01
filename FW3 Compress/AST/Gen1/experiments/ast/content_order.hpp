#pragma once
#include "ast.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <numeric>
#include <future>
#include <type_traits>
#include <vector>

namespace fw3::ast {
// Only ranks resident buffers. A collision can affect locality, never equality.
// Preserve input order for equal ranks and lengths.
template<std::size_t sample=1024, std::size_t word=8,class Input,class Visit=std::nullptr_t>
std::vector<std::size_t> contentOrder(std::size_t count,Input input,std::span<Kind> kinds={},
                                      std::size_t workers=1,Visit visit=nullptr,
                                      std::span<PreparedBlock> blocks={},std::size_t blockLimit=0) {
    static_assert(word>0 && word<=8 && sample>=word);
    struct Rank { std::uint32_t type; std::uint64_t prefix; std::size_t size; };
    std::vector<Rank> ranks(count);
    auto classify=[&](std::size_t first,std::size_t last) {
      for(std::size_t i=first;i<last;++i) {
        Bytes data=input(i);
        auto p=i<blocks.size() && blockLimit
            ?prepareFirst(data.first(std::min(data.size(),blockLimit)),sample,blocks[i])
            :analyze(data.first(std::min(data.size(),sample)));
        if constexpr(!std::is_same_v<Visit,std::nullptr_t>)visit(i,data);
        if(i<kinds.size())kinds[i]=p.kind;
        auto type=(unsigned(p.format)<<16)|(unsigned(p.kind)<<8)|unsigned(p.filter);
        std::uint64_t prefix=0;
        std::size_t start=0;
        if constexpr(word>=4) {
            if(i<blocks.size() && blocks[i].recipe==Recipe::match && blocks[i].length>=4) {
                auto bytes=std::bit_cast<std::array<Byte,4>>(blocks[i].seed.word);
                for(auto b:bytes)prefix=(prefix<<8)|b;
                start=4;
            }
        }
        for(auto j=start;j<std::min(data.size(),word);++j)prefix=(prefix<<8)|data[j];
        ranks[i]={type,prefix,data.size()};
      }
    };
    // The caller supplies immutable resident views. Keep ranking deterministic.
    // Fused first-block analysis visits additional windows outside the
    // prefix. Split this work earlier while keeping small batches local.
    auto lanes=std::clamp<std::size_t>(std::min(workers,count/(blocks.empty()?512:192)),1,blocks.empty()?4:8);
    std::vector<std::future<void>> tasks;
    auto stride=count/lanes;
    for(std::size_t i=1;i<lanes;++i)
        tasks.push_back(std::async(std::launch::async,classify,(i-1)*stride,i*stride));
    classify((lanes-1)*stride,count);
    for(auto& task:tasks)task.get();
    std::vector<std::size_t> ids(count);
    std::iota(ids.begin(),ids.end(),0);
    std::stable_sort(ids.begin(),ids.end(),[&](auto a,auto b){
        const auto& x=ranks[a];
        const auto& y=ranks[b];
        if(x.type!=y.type)return x.type<y.type;
        if(x.prefix!=y.prefix)return x.prefix<y.prefix;
        return x.size>y.size;
    });
    return ids;
}
}
