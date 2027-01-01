#pragma once
#include "run-copy.hpp"
namespace streamlab::spanrun {
// Lengths are nonnegative. Validate their sums once before using any
// truncated coordinates. Both sums must fit even for a malformed section.
template<U mode>struct Plan{
    static constexpr bool ends=mode&1,early=mode&2,hint=mode&4,tail=mode&8;
    static constexpr U style=(mode>>4)&3;
    static constexpr U pad=16*(style+1)-1;
    W gaps=0,matches=0;
    History history;
    void add(Cmd* cmds,U j,U l,U m,U r,B* dst,size_t prior,size_t cap){
        gaps+=l;matches+=m;
        U d=r;
        if constexpr(early)d=runner::expand(history,r);
        if constexpr(hint){
            U dist=early?d:r-3;
            W end=gaps+matches;
            if(end<=cap && dist-1<prior+end-m)
                _mm_prefetch((const char*)(dst+size_t(end-m)-dist),_MM_HINT_T0);
        }
        cmds[j]={ends?U(gaps):l,ends?U(gaps+matches):m,d};
    }
    static inline void copy(B* p,U d,U n){
        constexpr U width=pad+1;
        for(U i=0;i<width;i+=16)std::memmove(p+i,p+i-d,16);
        for(U i=width;i<n;i+=16)std::memcpy(p+i,p+i-d,16);
    }
    size_t finish(B* dst,size_t cap,size_t prior,const B* lit,size_t len,Cmd* cmds,U count){
        if(gaps>len || matches+len>cap)return runner::bad;
        History h;
        size_t pos=0,used=0;
        auto step=[&](U j,bool bulk) __attribute__((always_inline)){
            auto [x,y,r]=cmds[j];
            U d=early?r:runner::expand(h,r);
            size_t litEnd=ends?x:used+x;
            U l=U(litEnd-used);
            size_t at=pos+l;
            size_t end=ends?y:at+y;
            U m=U(end-at);
            if(d-1>=prior+at)return false;
            bool room=bulk || (end+pad<=cap && litEnd+16<=len);
            if(room && d>=std::min(16u,m)){
                std::memcpy(dst+pos,lit+used,16);
                for(U i=16;i<l;i+=16)std::memcpy(dst+pos+i,lit+used+i,16);
                copy(dst+at,d,m);
            }else{
                if(l)std::memcpy(dst+pos,lit+used,l);
                runner::scatter(dst+at,d,m);
            }
            pos=end;used=litEnd;
            return true;
        };
        U j=0;
        if constexpr(tail){
            // At least three bytes per later command. A literal source
            // with insufficient trailing bytes must use the checked loop.
            constexpr U keep=(pad+2)/3;
            if(len>=gaps+16)for(;j+keep<count;++j)if(!step(j,true))return runner::bad;
        }
        for(;j<count;++j)if(!step(j,false))return runner::bad;
        if(len>used)std::memcpy(dst+pos,lit+used,len-used);
        return pos+len-used;
    }
};
}
