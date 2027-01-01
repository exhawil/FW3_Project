#pragma once
#include <cstdint>
#include <cstring>
// One worker, one reset per frame. Position entries point to their
// originating pair. Counting a pair once avoids double-counting
// later hits at its two adjacent positions.
namespace misses {
using U=uint32_t;
struct Row{
    uint64_t probes,repeat,left,right,miss,plain,alias,back,
             consumed,fromLeft,fromRight,recovered,hitOrigin,fillOrigin,unknown,streak;
};
static_assert(sizeof(Row)==16*sizeof(uint64_t));
#ifdef SCOUT_TEXT
static Row stats[3][12];
#else
static Row stats[2][12];
#endif
static uint8_t origin[1<<22];
static uint8_t seen[1<<22];
constexpr U band(U gap){
    return !gap?0:gap<4?1:gap<8?2:gap<12?3:gap<16?4:gap<24?5:
        gap<32?6:gap<48?7:gap<64?8:gap<128?9:gap<256?10:11;
}
extern "C" __declspec(dllexport) void missTake(uint64_t* dst){
    std::memcpy(dst,stats,sizeof stats);
    std::memset(stats,0,sizeof stats);
    std::memset(origin,0,sizeof origin);
    std::memset(seen,0,sizeof seen);
}
struct Pair{
    Row* table;
    U pos,b;
    bool clear,prior;
    Pair(U policy,U offset,U gap,bool same,bool noTags,bool prevPlain)
        :table(stats[policy]),pos(offset),b(band(gap)),clear(noTags),prior(prevPlain){
        ++table[b].probes;
        table[b].alias+=same;
    }
    void fail(){
        ++table[b].miss;
        table[b].plain+=clear;
        table[b].streak+=prior && clear;
        origin[pos]=uint8_t(b+1);
        origin[pos+1]=uint8_t(b+17);
    }
    void win(U kind,U source,U len,bool before){
        auto& row=table[b];
        row.repeat+=kind==0;row.left+=kind==1;row.right+=kind==2;
        row.back+=before;
        if(kind){
            auto tag=origin[source];
            if(!tag)++row.unknown;
            else if(tag==64)++row.hitOrigin;
            else if(tag==65)++row.fillOrigin;
            else{
                U side=tag>16;
                auto& producer=table[tag-1-16*side];
                producer.fromLeft+=!side;producer.fromRight+=side;
                producer.recovered+=len;
                if(!seen[source-side]){++producer.consumed;seen[source-side]=1;}
            }
        }
        origin[pos]=origin[pos+1]=64;
    }
    static void fill(U pos){origin[pos]=65;}
};
}
