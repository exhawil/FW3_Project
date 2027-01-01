#pragma once
#include "ast.hpp"
#include <algorithm>
#include <cstring>
#include <numeric>
#include <optional>
#include <stdexcept>
#include <vector>

namespace fw3::ast {
// Large records can share their complete encoded payload. Keep smaller
// records in the history window to exploit partial matches.
inline bool independentRecord(std::uint64_t size,std::size_t window) noexcept {
    return size>window/2;
}
// Keep adjacent equal-sized inputs together without depending on file names.
// Stable ties preserve locality for generated replicas with the same length.
inline std::vector<std::size_t> recordOrder(std::span<const std::uint64_t> sizes) {
    std::vector<std::size_t> order(sizes.size());
    std::iota(order.begin(),order.end(),0);
    std::stable_sort(order.begin(),order.end(),[&](auto a,auto b){return sizes[a]>sizes[b];});
    return order;
}

// Inputs are already in decreasing size order. Keep a run of matching
// lengths together when possible, without inspecting the file contents.
inline std::vector<std::size_t> historyEnds(std::span<const std::uint64_t> sizes,
                                          std::size_t bytes,std::size_t files) {
    if(!bytes || !files)throw std::invalid_argument("history limits");
    std::vector<std::size_t> ends;
    std::size_t used=0,count=0;
    for(std::size_t i=0;i<sizes.size();) {
        const auto n=sizes[i];
        if(n>bytes)throw std::length_error("history record");
        const auto limit=n?std::min(files,bytes/std::size_t(n)):files;
        std::size_t copies=1;
        while(copies<limit && copies<sizes.size()-i && sizes[i+copies]==n)++copies;
        const auto total=std::size_t(n)*copies;
        if(total>bytes-used || copies>files-count) {
            ends.push_back(i);
            used=count=0;
        }
        used+=total;
        count+=copies;
        i+=copies;
    }
    if(count)ends.push_back(sizes.size());
    return ends;
}

// Only the current worker's fully decoded history may supply a copy.
// Check all bytes, including filtered and very short files missed by anchors.
inline std::optional<std::uint32_t> repeatOffset(Bytes history,Bytes input) noexcept {
    if(input.empty() || history.size()>UINT32_MAX)return {};
    auto end=history.size();
    for(unsigned i=0;i<8 && end>=input.size();++i) {
        end-=input.size();
        if(history[end]==input.front() && history[end+input.size()-1]==input.back() &&
           !std::memcmp(history.data()+end,input.data(),input.size()))return std::uint32_t(end);
    }
    return {};
}

inline bool restoreRepeat(Bytes history,std::uint32_t offset,Output target) noexcept {
    if(target.empty() || offset>history.size() || target.size()>history.size()-offset)return false;
    std::memcpy(target.data(),history.data()+offset,target.size());
    return true;
}

enum class RecordKind : Byte { normal=0, previous=129, uniform=130, tiny=131 };
struct RecordPlan {
    RecordKind kind;
    std::uint32_t offset=0;
};
inline RecordPlan recordPlan(Bytes history,Bytes data) noexcept {
    if(data.size()<=16)return {RecordKind::tiny};
    if(auto from=repeatOffset(history,data))return {RecordKind::previous,*from};
    // Endpoints and midpoint cheaply reject most buffers. Full comparison
    // is mandatory before representing the whole record by one byte.
    if(data.front()==data.back() && data.front()==data[data.size()/2] &&
       !std::memcmp(data.data(),data.data()+1,data.size()-1))
        return {RecordKind::uniform};
    return {RecordKind::normal};
}
}

