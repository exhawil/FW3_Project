#pragma once
#include "ast.hpp"
#include <algorithm>
#include <cstring>
#include <array>

namespace fw3::ast {
// Locality hint only. Equal keys never authorize a reference or skip a
// checksum. Use two minima over nonuniform, aligned samples.
inline std::uint64_t similarityKey(Bytes input) noexcept {
    auto plan=analyze(input);
    auto type=(unsigned(plan.format)<<8)|(unsigned(plan.kind)<<4)|unsigned(plan.filter);
    std::uint64_t a=UINT64_MAX,b=UINT64_MAX;
    for(std::size_t i=0;i+8<=input.size();i+=64) {
        std::uint64_t x=0;
        for(unsigned j=0;j<8;++j)x|=std::uint64_t(input[i+j])<<(8*j);
        if(std::uint32_t(x)==std::uint32_t(x>>32))continue;
        x=(x^(x>>30))*0xbf58476d1ce4e5b9ULL;
        x=(x^(x>>27))*0x94d049bb133111ebULL;
        x^=x>>31;
        a=std::min(a,x);
        b=std::min(b,(x<<32)|(x>>32));
    }
    return (std::uint64_t(type)<<48)|((a&0xffffff)<<24)|(b&0xffffff);
}

// Reject clusters formed by a common header alone. Inspect eight separated
// locations before selecting a shared compression context.
inline bool sharedBody(Bytes a,Bytes b) noexcept {
    if(a.size()!=b.size() || a.size()<128)return false;
    unsigned matches=0;
    for(unsigned k=0;k<8;++k) {
        const auto pos=(a.size()/16)*(k*2+1);
        matches+=std::equal(a.begin()+pos,a.begin()+pos+8,b.begin()+pos);
    }
    return matches>=6;
}

// An exact transform for equal-sized revisions. File zero stays intact.
struct SharedEdges {
    std::uint16_t head{},tail{};
    bool valid(std::size_t unit) const noexcept {
        return unit && unit<=UINT16_MAX && unsigned(head)+tail<=unit;
    }
    std::size_t length(std::size_t total,std::size_t unit) const noexcept {
        if(!valid(unit)||total<unit||total%unit)return 0;
        return total-(total/unit-1)*(head+tail);
    }
    bool transform(Output data,std::size_t unit,bool inverse) const noexcept {
        if(!length(data.size(),unit))return false;
        if(!head&&!tail)return true;
        const auto middle=unit-head-tail;
        auto base=data.data();
        for(std::size_t i=1;i<data.size()/unit;++i) {
            const auto j=inverse?data.size()/unit-i:i;
            auto full=base+j*unit;
            auto packed=base+unit+(j-1)*middle;
            if(!inverse) {
                if(middle)std::memmove(packed,full+head,middle);
            } else {
                if(middle)std::memmove(full+head,packed,middle);
                std::memcpy(full,base,head);
                if(tail)std::memcpy(full+unit-tail,base+unit-tail,tail);
            }
        }
        return true;
    }
};

template<class Id,class Block>
SharedEdges commonEdges(std::span<const Id> ids,Block block) {
    if(ids.size()<2)return {};
    const Bytes a=block(ids.front());
    if(a.empty()||a.size()>UINT16_MAX)return {};
    std::size_t h=a.size(),t=a.size();
    for(auto id:ids.subspan(1)) {
        const Bytes b=block(id);
        if(b.size()!=a.size())return {};
        h=std::mismatch(a.begin(),a.begin()+h,b.begin()).first-a.begin();
        // Keep the two bounds independent until all members were examined.
        auto i=a.size();
        while(i>=a.size()-t+8 && !std::memcmp(a.data()+i-8,b.data()+i-8,8))i-=8;
        while(i>a.size()-t && a[i-1]==b[i-1])--i;
        t=a.size()-i;
        if(!h&&!t)break;
    }
    return {std::uint16_t(h),std::uint16_t(std::min(t,a.size()-h))};
}

// Input order is a permutation ranked by similarity. The selected groups
// occupy its front. The caller supplies the cost of storing the permutation.
template<unsigned unit,unsigned width,std::size_t files,class Block>
unsigned selectRevisions(std::array<std::uint16_t,files>& order,
                         std::array<SharedEdges,files/width>& edges,
                         std::array<bool,files/width>& joined,
                         std::size_t overhead,Block block) {
    static_assert(files && files<=UINT16_MAX && width>=2 && files%width==0);
    static_assert(unit>=128 && unit<=UINT16_MAX);
    edges.fill({});
    std::array<bool,files> used{};
    joined.fill(false);
    unsigned count=0;
    auto candidates=order;
    auto accept=[&](unsigned i,SharedEdges e) {
        edges[count/width]=e;
        joined[count/width]=true;
        for(unsigned j=i;j<i+width;++j) {
            auto id=candidates[j];
            used[id]=true;
            order[count++]=id;
        }
    };
    auto ranked=order;
    std::array<std::uint64_t,files> keys;
    for(unsigned offset:{unit/16,unit-unit/16-8}) {
        if(count==files)break;
        unsigned n=0;
        for(auto id:ranked)if(!used[id]) {
            candidates[n++]=id;
            std::memcpy(&keys[id],block(id).data()+offset,8);
        }
        std::stable_sort(candidates.begin(),candidates.begin()+n,[&](auto a,auto b){return keys[a]<keys[b];});
        for(unsigned i=0;i+width<=n;) {
            if(keys[candidates[i]]!=keys[candidates[i+width-1]]){++i;continue;}
            auto e=commonEdges(std::span<const std::uint16_t>(candidates.data()+i,width),block);
            if(e.head+e.tail>=unit/2)accept(i,e);
            i+=width;
        }
    }
    unsigned n=0;
    for(auto id:ranked)if(!used[id])candidates[n++]=id;
    unsigned hitsTotal=0;
    for(unsigned i=0;i<n;i+=width) {
        unsigned hits=0;
        for(unsigned j=i+1;j<i+width;++j)
            hits+=sharedBody(block(candidates[j-1]),block(candidates[j]));
        if(hits<width/2)continue;
        hitsTotal+=hits;
        accept(i,{});
    }
    // Budget one eighth of a file per sampled match against the index.
    if(!edges.front().head&&!edges.front().tail &&
       hitsTotal*(unit/8)<overhead) {
        count=0;
        used.fill(false);
        joined.fill(false);
    }
    auto selected=count/width;
    // Preserve original locality among unrelated files.
    for(unsigned i=0;i<files;++i)if(!used[i])order[count++]=std::uint16_t(i);
    return selected;
}
}
