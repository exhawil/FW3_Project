#pragma once
#include "balance-walk.hpp"
#include "balance-tail.hpp"
namespace balance {
inline uint64_t score(Packet p,size_t raw,unsigned mode){
    if(mode==1){
        bool sparse=p.size()>=10 && p[0]!=243 && p[9]==139;
        return raw/8+(sparse?0:std::min(p.size(),raw/2));
    }
#ifdef BALANCE_FRONT
    // No chasing block descriptors. Treat near-raw standard frames
    // separately and price mapped tiles in units of packed bytes.
    return frontCost(p,raw);
#else
    Hints h=Hints::read(p,raw);
    Census c{};
    if(!c.walk<false>(p,raw,h.tag))c={};
    uint64_t n=raw,r=h.records,map=uint64_t(h.tiles)*16384,cmd=c.commands,tok=c.tokens;
    if(mode==2)return n*5+1280*r+3*map+32*cmd+9*tok;
    return 3*(n+(h.tag==139?0:n))+2304*r+8*map+336*cmd+40*tok;
#endif
}
struct Order{
    std::vector<uint64_t> work;
    template<class Frame,class Length>
    void plan(std::span<size_t> out,unsigned mode,Frame frame,Length length){
        std::iota(out.begin(),out.end(),size_t{});
        if(!mode)return;
        work.resize(out.size());
        auto span=out;
#ifdef BALANCE_FRONT
#ifdef BALANCE_GATE
        if(mode>=2){
            if(workers<=1 || span.size()<=workers)return;
            if(workers<span.size()-workers)span=span.last(workers*2);
        }
#else
        if(mode==3)span=span.last(std::min(span.size(),size_t(2)*workers));
#endif
#endif
        for(auto i:span)work[i]=score(frame(i),length(i),mode);
#ifdef BALANCE_GATE
        if(mode==3){
            uint64_t total=0,dev=0;
            for(auto i:span)total+=work[i];
            auto avg=total/span.size();
            for(auto i:span)dev+=work[i]>avg?work[i]-avg:avg-work[i];
            if(dev<=total/4)return;
        }
#endif
        std::sort(span.begin(),span.end(),[&](size_t a,size_t b){
            return work[a]==work[b]?a<b:work[a]>work[b];
        });
    }
    size_t workers=1;
};
}
