#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace fw3::ast::io {
inline constexpr std::size_t replicaRows=16;

// Files of a single size already occupy fixed history windows. The
// decoder derives those boundaries independently. Move whole columns
// only, and only when fewer columns would cross a boundary.
struct ReplicaWindows {
    struct Band {std::size_t first=0,count=0;};
    std::array<Band,replicaRows+1> bands{};

    void pack(std::span<std::size_t> ids,std::span<std::size_t> destinations,
              std::size_t row,std::size_t width,std::size_t phase) const {
        if(width<2 || width>31 || phase>=width || ids.size()<=width-phase)return;
        std::size_t types=0,before=0,total=0,smallest=0,largest=0;
        for(std::size_t k=2;k<=replicaRows;++k) {
            const auto [first,count]=bands[k];
            if(!count)continue;
            if(k>width || first>ids.size() || count>(ids.size()-first)/k)return;
            total+=count*k;
            if(!types)smallest=k;
            largest=k;
            ++types;
            for(std::size_t i=0;i<count;++i)
                before+=(phase+first+i*k)%width+k>width;
        }
        if(types<2 || !before || total!=ids.size())return;
        // If the larger columns already fill complete windows and the
        // two sizes cannot mix exactly, there is no alternative first
        // full window for this largest-first search. Avoid both buffers.
        if(!phase && types==2 && width%largest==0 && !bands[largest].first) {
            auto left=width-largest;
            while(left && left%smallest)left-=largest;
            if(!left)return;
        }

        auto remaining=bands;
        std::vector<std::size_t> moved(ids.size()),to(ids.size());
        std::size_t used=0,after=0;
        auto take=[&](std::size_t k) {
            auto& b=remaining[k];
            after+=(phase+used)%width+k>width;
            for(std::size_t j=0;j<k;++j) {
                to[b.first]=used;
                moved[used++]=ids[b.first++];
            }
            --b.count;
        };
        while(used<ids.size()) {
            auto room=width-(phase+used)%width;
            // Bit i says that i slots can be filled by the available
            // columns up to this size. Reconstruct a fit largest first.
            std::uint32_t reachable[replicaRows+1]{};
            reachable[1]=1;
            for(std::size_t k=2;k<=replicaRows;++k) {
                auto mask=reachable[k-1];
                const auto n=std::min(room/k,remaining[k].count);
                for(std::size_t j=0;j<n;++j)mask|=mask<<k;
                reachable[k]=mask;
            }
            if(reachable[replicaRows]&(1u<<room)) {
                for(auto k=replicaRows;k>=2 && room;--k) {
                    auto n=std::min(room/k,remaining[k].count);
                    while(n && !(reachable[k-1]&(1u<<(room-k*n))))--n;
                    room-=n*k;
                    for(std::size_t j=0;j<n;++j)take(k);
                }
            } else {
                // Retain the previous order until the next opportunity.
                for(auto k=replicaRows;k>=2;--k)if(remaining[k].count) {
                    take(k);
                    break;
                }
                if(after>=before)return;
            }
        }
        std::copy(moved.begin(),moved.end(),ids.begin());
        for(auto& pos:destinations)if(pos!=SIZE_MAX)pos=row+to[pos-row];
    }
};
}
