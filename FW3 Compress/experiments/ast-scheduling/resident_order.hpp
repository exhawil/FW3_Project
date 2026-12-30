#pragma once
#include <algorithm>
#include <bit>
#include <cstdint>
#include <cstring>
#include <numeric>
#include <span>
#include <vector>

namespace fw3::ast::io::research {
// Diagnostic only. Sampling a file on disk would add random I/O.
inline std::uint64_t residentCost(std::span<const std::uint8_t> data) {
    if(data.size()<4096)return 0;
    // Hash every fourth pair first. A nearly full random sample is usually
    // stored, so it need not enter the denser overlapping word scan.
    std::uint64_t pairs[8]{};
    const std::uint8_t* samples[4];
    for(unsigned i=0;i<4;++i) {
        const auto* p=data.data()+(data.size()-256)*(i+1)/5;
        samples[i]=p;
        for(unsigned j=0;j<256;j+=4) {
            std::uint16_t w;
            std::memcpy(&w,p+j,2);
            const auto h=(w*2654435761u)>>23;
            pairs[h>>6]|=std::uint64_t(1)<<(h&63);
        }
    }
    unsigned pairCount=0;
    for(auto v:pairs)pairCount+=std::popcount(v);
    // 256 independent draws occupy about 202 of the 512 buckets on average.
    // The cutoff is empirical and affects only dispatch order.
    if(pairCount>=185)return 0;
    // Reuse the same four windows, including their last complete word.
    std::uint64_t words[32]{};
    for(const auto* p:samples) {
        for(unsigned j=0;j<=252;++j) {
            std::uint32_t w;
            std::memcpy(&w,p+j,4);
            const auto h=(w*2654435761u)>>21;
            words[h>>6]|=std::uint64_t(1)<<(h&63);
        }
    }
    unsigned wordCount=0;
    for(auto v:words)wordCount+=std::popcount(v);
    return std::uint64_t(data.size())*wordCount;
}

// Restrict the experiment to a partial second wave. Each ticket still owns
// the original block and digest. No block boundaries or dependencies change.
template<class Chunk>
std::vector<std::size_t> residentOrder(std::size_t count,std::size_t workers,Chunk chunk) {
    if(workers<2 || count<=workers || count-workers>=workers)return {};
    std::vector<std::size_t> ids(count);
    std::iota(ids.begin(),ids.end(),0);
    std::vector<std::uint64_t> keys(count);
    for(std::size_t i=0;i<count;++i)keys[i]=residentCost(chunk(i));
    auto heavier=[&](auto a,auto b){return keys[a]>keys[b];};
    std::stable_sort(ids.begin(),ids.end(),heavier);
    return ids;
}
} // namespace fw3::ast::io::research
