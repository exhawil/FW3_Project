#pragma once
#include "range-rank.hpp"
namespace streamlab::burst {
// The input is the checked Pulse alphabet. Gap and length are each
// bounded by 128 KiB. Available history may start before this block.
template<U mode>struct Copy {
    static constexpr bool pair=mode&1,skip=mode&2,thin=mode&4,shortOnly=mode&8;
    static constexpr U gap=thin?16:32;
    template<U width>static size_t apply(B* dst,size_t cap,size_t prior,const B* lit,size_t len,
                                         const Cmd* cmds,U count){
        spanrun::Recent<3> history;
        size_t pos=0;
        auto fast=[&](Cmd a,U d){
            if(!skip || a.literal){
                std::memcpy(dst+pos,lit,gap);
                if constexpr(!shortOnly)
                    for(U j=gap;j<a.literal;j+=gap)std::memcpy(dst+pos+j,lit+j,gap);
            }
            auto q=dst+pos+a.literal;
            for(U j=0;j<width;j+=32)std::memmove(q+j,q+j-d,32);
            if constexpr(!shortOnly)
                for(U j=width;j<a.match;j+=32)std::memcpy(q+j,q+j-d,32);
            pos+=a.literal+a.match;
            lit+=a.literal;len-=a.literal;
        };
        auto fits=[](Cmd a,U d){
            bool ok=d>=std::min(a.match,32u);
            if constexpr(shortOnly)ok&=(a.literal<=gap)&(a.match<=width);
            return ok;
        };
        auto scalar=[&](Cmd a,U d){
            if(a.literal>len || a.literal+a.match>cap-pos)return false;
            if(a.literal)std::memcpy(dst+pos,lit,a.literal);
            runner::scatter(dst+pos+a.literal,d,a.match);
            pos+=a.literal+a.match;lit+=a.literal;len-=a.literal;
            return true;
        };
        U i=0;
        if constexpr(pair){
            for(;i+1<count;i+=2){
                Cmd a=cmds[i],b=cmds[i+1];
                U d=history.next(a.distance),e=history.next(b.distance);
                U first=a.literal+a.match,gaps=a.literal+b.literal;
                if((d-1>=prior+pos+a.literal)|(e-1>=prior+pos+first+b.literal))return runner::bad;
                // The second end dominates the first for both buffers.
                // Each match must still see its own history and period.
                if((gaps+gap<=len)&(first+b.literal+b.match+width-1<=cap-pos)&fits(a,d)&fits(b,e)){
                    fast(a,d);fast(b,e);
                }else if(!scalar(a,d)||!scalar(b,e))return runner::bad;
            }
        }
        for(;i<count;++i){
            Cmd a=cmds[i];
            U d=history.next(a.distance);
            if(d-1>=prior+pos+a.literal)return runner::bad;
            if((a.literal+gap<=len)&(a.literal+a.match+width-1<=cap-pos)&fits(a,d))fast(a,d);
            else if(!scalar(a,d))return runner::bad;
        }
        if(len>cap-pos)return runner::bad;
        if(len)std::memcpy(dst+pos,lit,len);
        return pos+len;
    }
    static size_t finish(B* dst,size_t cap,size_t prior,const B* lit,size_t len,const Cmd* cmds,U n){
        if(len>cap)return runner::bad;
        if(cap-len>W(n)*21)return apply<64>(dst,cap,prior,lit,len,cmds,n);
        return apply<32>(dst,cap,prior,lit,len,cmds,n);
    }
};
}
