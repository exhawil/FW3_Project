#pragma once
#include "ast.hpp"
#include <algorithm>
#include <array>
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

// The size order places equal-length siblings next to each other. Search
// every possible preceding sibling in a full history group.
inline constexpr std::size_t historyRecords=24;
// A routing hint only. Ignore a common header and trailer and tolerate
// two edited fields. The encoder still verifies every actual reference.
inline bool similarReplica(Bytes a,Bytes b) noexcept {
    if(a.size()!=b.size() || a.size()<512)return false;
    unsigned misses=0;
    for(unsigned i:{4u,2u,6u,1u,3u,5u,7u}) {
        const auto at=(a.size()/8)*i-8;
        if(std::memcmp(a.data()+at,b.data()+at,16) && ++misses>2)return false;
    }
    return true;
}
struct RecordDelta {
    std::uint32_t from=0,before=0,after=0,suffixFrom=0;
    std::uint32_t middle=0,firstLiterals=0;
};
inline constexpr std::size_t fieldLimit=16;

// The first mismatch is known. Test a bounded gap and prove that the
// remaining suffix matches before narrowing the gap from the right.
inline RecordDelta changedField(Bytes old,Bytes input,std::size_t from,std::size_t first) noexcept {
    constexpr std::size_t gap=fieldLimit,minimum=referenceMinimum;
    const auto n=input.size();
    if(n<512 || old.size()<n || old.size()>0xffffff || from>0xffffff-old.size() || first>=n)return {};
    if(first<minimum && first>=gap)return {};
    auto end=first+std::min(gap,n-first);
    // Decreasing lengths allow a deletion as well as a replacement.
    // Compare the suffix relative to the end of the preceding record.
    auto tail=old.last(n);
    const auto second=std::size_t(std::mismatch(input.begin()+end,input.end(),tail.begin()+end).first-input.begin());
    const auto floor=first+std::size_t(old.size()==n);
    while(end>floor && tail[end-1]==input[end-1])--end;
    const auto before=first>=minimum?first:0;
    if(second<n) {
        // A second edit is worthwhile only when the intervening run can
        // become a complete command. Do not rescan it or search a third gap.
        if(second-end<minimum || end-before>gap)return {};
        auto last=second+std::min(gap,n-second);
        if(n-last && std::memcmp(tail.data()+last,input.data()+last,n-last))return {};
        while(last>second+1 && tail[last-1]==input[last-1])--last;
        const auto after=n-last>=minimum?n-last:0;
        if(n-second-after>gap)return {};
        return {std::uint32_t(from),std::uint32_t(before),std::uint32_t(after),
                std::uint32_t(from+old.size()-after),std::uint32_t(second-end),std::uint32_t(end-before)};
    }
    const auto after=n-end>=minimum?n-end:0;
    if(n-before-after>gap)return {};
    return {std::uint32_t(from),std::uint32_t(before),std::uint32_t(after),
            std::uint32_t(from+old.size()-after)};
}
// Only the current worker's fully decoded history may supply a copy.
// Check all bytes, including filtered and very short files missed by anchors.
inline std::optional<std::uint32_t> repeatOffset(Bytes history,Bytes input,RecordDelta* delta=nullptr) noexcept {
    if(input.empty() || history.size()>UINT32_MAX)return {};
    auto end=history.size();
    auto probe=input.size()/2;
    for(std::size_t i=1;i<historyRecords && end>=input.size();++i) {
        end-=input.size();
        const auto* p=history.data()+end;
        if(*p!=input.front() || p[probe]!=input[probe] || p[input.size()-1]!=input.back()) {
            if(i!=1 || !delta || p[input.size()/4]!=input[input.size()/4] ||
               p[input.size()*3/4]!=input[input.size()*3/4])continue;
        }
        const auto mismatch=std::mismatch(input.begin(),input.end(),p).first;
        if(mismatch==input.end())return std::uint32_t(end);
        // Related files often differ in the same field. Probe it first on
        // the next candidate, but verify every byte before returning a hit.
        probe=std::size_t(mismatch-input.begin());
        if(delta) {
            *delta=changedField(history.subspan(end,input.size()),input,end,probe);
            delta=nullptr;
        }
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
    RecordDelta delta{};
};
inline RecordPlan recordPlan(Bytes history,Bytes data,std::size_t previous=0) noexcept {
    // A reference costs five bytes. Keep a literal on ties. The existing
    // uniform record is shorter still, but is valid only above 16 bytes.
    if(data.size()<=4)return {RecordKind::tiny};
    // Endpoints and midpoint cheaply reject most buffers. Full comparison
    // is mandatory before representing the whole record by one byte.
    if(data.size()>16 && data.front()==data.back() && data.front()==data[data.size()/2] &&
       !std::memcmp(data.data(),data.data()+1,data.size()-1))
        return {RecordKind::uniform};
    RecordDelta delta;
    auto* candidate=data.size()>=512 && data.size()<=(1u<<20) && history.size()>=data.size() &&
                    history.size()<=0xffffff?&delta:nullptr;
    if(auto from=repeatOffset(history,data,candidate))return {RecordKind::previous,*from};
    if(candidate && previous>data.size() && previous<=history.size()) {
        const auto old=history.last(previous);
        // A useful prefix must reach the minimum reference length.
        if(old.front()==data.front() && old[referenceMinimum-1]==data[referenceMinimum-1]) {
            const auto mismatch=std::mismatch(data.begin(),data.end(),old.begin()).first;
            const auto from=history.size()-previous;
            if(mismatch==data.end())return {RecordKind::previous,std::uint32_t(from)};
            const auto prefix=std::size_t(mismatch-data.begin());
            if(prefix>=referenceMinimum && !delta.before && !delta.after && !delta.middle)
                delta=changedField(old,data,from,prefix);
        }
    }
    if(data.size()<=16)return {RecordKind::tiny};
    return {RecordKind::normal,0,delta};
}

// Keep source boundaries in worker-local memory. The stable size order
// and decoder's history windows are unchanged. Samples reject candidates
// only; all referenced bytes are proved against the current window.
class RecordHistory {
    struct Entry { std::uint64_t key; std::uint32_t start,size; };
    std::array<Entry,historyRecords> entries;
    std::size_t count=0,previous=0;
    static std::uint64_t sample(Bytes data) noexcept {
        std::uint32_t a,b;
        std::memcpy(&a,data.data()+referenceMinimum-sizeof(a),sizeof(a));
        std::memcpy(&b,data.data()+data.size()-referenceMinimum,sizeof(b));
        return (std::uint64_t(a)<<32)|b;
    }
public:
    RecordPlan plan(Bytes history,Bytes data) noexcept {
        if(history.empty())count=previous=0;
        auto result=recordPlan(history,data,previous);
        previous=data.size();
        if(data.size()<512 || data.size()>(1u<<20) || history.size()>0xffffff ||
           count==entries.size())return result;
        const auto key=sample(data);
        const auto current=count++;
        entries[current]={key,std::uint32_t(history.size()),std::uint32_t(data.size())};
        if(result.kind!=RecordKind::normal || result.delta.before || result.delta.after ||
           result.delta.middle || current<2)return result;
        unsigned budget=2;
        std::size_t prefixCandidate=current;
        for(auto i=current-1;i>0;--i) {
            const auto& e=entries[i-1];
            if((e.key>>32)!=(key>>32) || e.size<data.size() || e.start>history.size() ||
               e.size>history.size()-e.start)continue;
            const auto old=history.subspan(e.start,e.size);
            if(e.key!=key) {
                if(prefixCandidate==current && e.size>data.size() &&
                   !std::memcmp(old.data()+data.size()-16,data.data()+data.size()-16,16))
                    prefixCandidate=i-1;
                continue;
            }
            const auto mismatch=std::mismatch(data.begin(),data.end(),old.begin()).first;
            if(mismatch==data.end())return {RecordKind::previous,e.start};
            const auto d=changedField(old,data,e.start,std::size_t(mismatch-data.begin()));
            if(d.before || d.after || d.middle)return {RecordKind::normal,0,d};
            if(!--budget)break;
        }
        if(prefixCandidate!=current) {
            const auto start=entries[prefixCandidate].start;
            if(!std::memcmp(history.data()+start,data.data(),data.size()))
                return {RecordKind::previous,start};
        }
        return result;
    }
};
}

