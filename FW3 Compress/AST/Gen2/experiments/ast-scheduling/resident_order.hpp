#pragma once
#include <algorithm>
#include <bit>
#include <cstdint>
#include <cstring>
#include <numeric>
#include <span>
#include <vector>

namespace fw3::ast::io {
// Use only bytes already being read. This estimate never changes a recipe.
inline bool likelyStored(std::span<const std::uint8_t> data) {
    if(data.size()<4096)return true;
    std::uint64_t pairs[8]{};
    for(unsigned i=0;i<4;++i) {
        const auto* p=data.data()+(data.size()-256)*(i+1)/5;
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
    return pairCount>=185;
}

// For a short queue of independent RAM records, avoid leaving a long
// text region to the last few workers. A few samples never change a
// record boundary, the chosen codec or its logical index.
template<class Chunk>
std::vector<std::size_t> waveOrder(std::size_t count,std::size_t workers,Chunk chunk) {
    if(workers<2 || count<=workers || count<8 || count/workers>=4)return {};
    std::vector<std::uint64_t> keys(count);
    std::size_t text=0,binary=0;
    for(std::size_t i=0;i<count;++i) {
        const auto data=chunk(i);
        if(data.size()<1024)continue;
        unsigned letters=0;
        for(unsigned k=0;k<4;++k) {
            const auto* p=data.data()+((data.size()-256)/8)*(2*k+1);
            for(unsigned j=0;j<256;++j) {
                letters+=unsigned((p[j]|32)-'a')<26;
            }
        }
        text+=letters>=512;
        binary+=letters<128;
        keys[i]=std::uint64_t(data.size())*(1024+letters);
    }
    // Avoid reordering uniform queues and isolated text fragments.
    const auto quarter=count/4+(count%4!=0);
    if(text<quarter || binary<quarter)return {};
    // Count distinct byte values only on the low-letter records of a
    // mixed input. A small alphabet often indicates cheap repeated data.
    for(std::size_t i=0;i<count;++i) {
        const auto data=chunk(i);
        if(data.size()<1024 || keys[i]>=std::uint64_t(data.size())*1152)continue;
        std::uint64_t seen[4]{};
        for(unsigned k=0;k<4;++k) {
            const auto* p=data.data()+((data.size()-256)/8)*(2*k+1);
            for(unsigned j=0;j<256;++j)seen[p[j]>>6]|=std::uint64_t(1)<<(p[j]&63);
        }
        unsigned alphabet=0;
        for(auto v:seen)alphabet+=std::popcount(v);
        if(alphabet<48)keys[i]=std::uint64_t(data.size())*512;
    }
    std::vector<std::size_t> ids(count);
    std::iota(ids.begin(),ids.end(),0);
    std::stable_sort(ids.begin(),ids.end(),[&](auto a,auto b){return keys[a]>keys[b];});
    return ids;
}
} // namespace fw3::ast::io

namespace fw3::ast::io::research {
inline std::uint64_t residentCost(std::span<const std::uint8_t> data) {
    if(likelyStored(data))return 0;
    // Reuse the same four windows, including their last complete word.
    std::uint64_t words[32]{};
    for(unsigned i=0;i<4;++i) {
        const auto* p=data.data()+(data.size()-256)*(i+1)/5;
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
