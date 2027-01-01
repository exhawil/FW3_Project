#pragma once
// Diagnostic only. A shadow entry tracks the source of the last write to
// an actual parser slot. Paired probes always observe both slots first.
#include <vector>
#include <cstdint>
#include <cstring>
#include <cstdlib>
namespace writeAudit {
struct Item {
    unsigned pos=0,prior=0,group=0;
};
struct Count {
    uint64_t writes=0,identicalKey=0,uses=0,matched=0,shortHits=0,substitute=0;
};
struct Trace {
    std::vector<Item> entries;
    Count totals[18]{};
    unsigned pairs=0,direct=0,repeat=0,backfills=0;
    void clear(unsigned log){
        entries.assign(1u<<log,{});
        for(auto& c:totals)c={};
        pairs=direct=repeat=backfills=0;
    }
    void put(size_t slot,unsigned pos,unsigned group,const unsigned char* frame,unsigned width){
        auto& x=entries[slot];
        auto& c=totals[group];
        ++c.writes;
        c.identicalKey+=x.pos && !std::memcmp(frame+pos-1,frame+x.pos-1,width);
        x={pos,x.pos,group};
    }
    void use(size_t slot,unsigned pos,unsigned lower,unsigned back,size_t len,const unsigned char* frame){
        auto x=entries[slot];
        if(!pos || x.pos!=pos || pos<lower+back)std::abort();
        auto& c=totals[x.group];
        ++c.uses;c.matched+=len;c.shortHits+=len<=8;
        // Did the displaced position match all the same source bytes?
        // This is a local counterfactual, not a claim of equal bit cost.
        if(x.prior>=lower+back && !std::memcmp(frame+x.prior-1-back,frame+pos-1-back,len))
            ++c.substitute;
    }
};
inline thread_local Trace trace;
}
