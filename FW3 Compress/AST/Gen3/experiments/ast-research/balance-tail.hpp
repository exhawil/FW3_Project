#pragma once
#include "balance-cost.hpp"
namespace balance {
// Only scheduling hints. The decoder independently validates each packet.
inline uint64_t frontCost(Packet p,size_t raw){
    const auto h=Hints::read(p,raw);
    const uint64_t base=raw/8;
    if(h.tag==139)return base+32ull*h.records;
    if(h.tag==175 && p.size()>=raw*3/4)return base+raw/16;
    return base+std::min(p.size(),raw/2)+4096ull*h.tiles;
}
// One instance per batch owner. Prepare before dispatch, then index
// concurrently without mutation. The untouched prefix needs no index.
class TailOrder {
    struct Entry{uint64_t cost;size_t index;};
    std::vector<Entry> slots;
    size_t start=0;
public:
    template<class Frame,class Length>
    bool prepare(size_t count,size_t workers,Frame frame,Length length){
        slots.clear();start=count;
        if(workers<=1 || count<=workers)return false;
        const size_t n=workers+std::min(workers,count-workers);
        slots.reserve(n);
        uint64_t total=0,dev=0;
        for(size_t i=count-n;i<count;++i){
            auto v=frontCost(frame(i),length(i));
            slots.push_back({v,i});total+=v;
        }
        const auto mean=total/n;
        for(auto e:slots)dev+=e.cost>mean?e.cost-mean:mean-e.cost;
        if(dev<=total/4)return false;
        std::sort(slots.begin(),slots.end(),[](Entry a,Entry b){
            return a.cost==b.cost?a.index<b.index:a.cost>b.cost;
        });
        start=count-n;return true;
    }
    size_t operator[](size_t i)const{return i<start?i:slots[i-start].index;}
    size_t scratchBytes()const{return slots.capacity()*sizeof(Entry);}
};
}
