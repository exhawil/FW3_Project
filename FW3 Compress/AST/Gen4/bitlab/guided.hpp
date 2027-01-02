#pragma once
#include "walk.hpp"
namespace g4 {
struct GuideRule {
    u32 history,behind,ahead,price,extra;
};
constexpr GuideRule guideRules[]={
    {5,4,7,16,0},{5,4,7,4,0},{5,4,7,32,0},{5,4,7,8,1},
    {5,5,5,8,0},{4,5,8,8,0},{5,8,4,8,0},{7,4,5,8,0},
    {2,6,8,8,0},{0,7,8,8,1},{4,7,8,8,1},{4,7,9,4,1},
    {4,6,8,8,2},{5,4,7,8,2},{5,4,7,8,3},{6,6,6,8,3}
};
// Both the bits just answered and bits still ahead in the dictionary are
// available. A path change also tells the reader where evidence is weak.
template<bool enc,class IO>
inline void guided(IO &io,const TiledPath &path,const Tape &ref,const Tape &x,Tape &out,u32 id) {
    require(id<std::size(guideRules));
    const auto [history,behind,ahead,weight,extra]=guideRules[id];
    std::vector<Vote> byKey(1u<<(history+behind+ahead)),mid(1u<<14);
    Vote run[16]{},h[256]{};
    u32 pos=path.begin,past=0,streak=0,prev=0;
    const u32 hm=(1u<<history)-1,rm=(1u<<behind)-1,fm=(1u<<ahead)-1;
    for(u32 j=0;j<path.q.size();++j) {
        const auto q=path.q[j],w=path.zone;
        const bool first=j && q!=path.q[j-1]+w;
        const bool last=j+1<path.q.size() && q+w!=path.q[j+1];
        for(u32 offset=0;offset<w;offset+=32) {
            const u64 upcoming=ref.at(q+offset);
            const auto n=std::min(w-offset,32u);
            u32 data=enc?u32(x.at(pos)):0;
            for(u32 i=0;i<n;++i) {
                const u32 future=u32(upcoming>>i),r=future&1,slot=i+offset;
                const u32 border=(first && slot<4)+2*(last && slot+4>=w);
                const auto code=((((past&hm)<<behind)|(prev&rm))<<ahead)|(future&fm);
                auto &a=run[std::min(streak,15u)];
                auto &b=h[past&255];
                auto &c=byKey[code];
                u32 z=b.adjust(a.adjust(scale/2,4),8);
                u32 key=0;
                switch(extra) {
                    case 1:key=((past&15)<<10)|((prev&15)<<6)|(future&63);break;
                    case 2:key=(border<<12)|((past&15)<<8)|((prev&7)<<5)|(future&31);break;
                    case 3:key=((past&15)<<10)|((prev&15)<<6)|(future&63);break;
                }
                auto &m=mid[key];
                if(extra) z=m.adjust(z,8);
                z=std::clamp(c.adjust(z,weight),1u,scale-1);
                u32 answer;
                if constexpr(enc) {
                    answer=((data>>i)&1)^r;
                    io.events.push_back(u16(z+(answer<<probBits)));
                } else {
                    answer=io.ans.pop(z,io.r);
                    data|=(answer^r)<<i;
                }
                a.add(answer);b.add(answer);c.add(answer);
                if(extra) m.add(answer);
                streak=answer?0:streak+1;
                past=(past<<1)|answer;
                prev=(prev<<1)|(extra==3?answer^r:r);
            }
            if constexpr(!enc) out.put(data,n);
            pos+=n;
        }
    }
}
inline Tape guidedCode(const Tape &x,const Tape &ref,const TiledPath &path,u32 id,u32 refId,u32 level,u32 shift=0) {
    auto b=walkHeader(x,path,id,refId,level,shift);
    Decisions io;io.events.reserve(path.q.size()*path.zone);
    Tape empty;
    guided<true>(io,path,ref,x,empty,id);io.finish(b);return b;
}
inline bool preferWalk(const Tape &x,const Borrowed &ref,const Tape &y,const Trail &v,u32 choice) {
    // Sample the same eight target intervals for the posterior and the
    // explicit path. Both pay the cost of jumps between sample intervals.
    Trail part;
    part.count=std::min(8u,v.count);
    Tape trial(frameBits);
    for(u32 j=0;j<part.count;++j) {
        const u32 i=(2*j+1)*v.count/(2*part.count);
        part.q[j]=v.q[i];
        trial.append(x,(v.first+i)*1024,1024);
    }
    trial.n=frameBits;
    const auto a=foreignCode(trial,ref,0,1,part,choice);
    const auto b=guidedCode(trial,y,traceWalk(trial,y,part,16),6,0,1);
    return b.n<a.n;
}
inline Tape restoreGuided(const Tape &b,const Tape &ref,u32 refId,u32 level,u32 shift=0) {
    Reader r{b};require(r.get(1)+1==level && r.get(G4_WINDOW)==refId);
    require(readShift(r,shift!=0)==shift);
    u32 id=0;
    const auto path=walkRead(r,id);
    Tape out(frameBits);r.emit(out,path.begin);
    const auto at=r.p,tail=frameBits-path.begin-u32(path.q.size())*path.zone;
    require(tail<=r.t.n-r.p);r.p+=tail;
    Restore io(r);
    guided<false>(io,path,ref,out,out,id);io.ans.finish(r);
    out.append(b,at,tail);
    return out;
}
inline Tape undoGuided(const Envelope &e,u32 index,std::span<const Borrowed> prev,
                       std::span<const u32> levels,const std::atomic<u32> *ready) {
    require(e.n==frameBits && index<groupCap && index<levels.size());
    Reader r{e.body};
    const u32 level=1+r.get(1),base=r.get(G4_WINDOW);
    require(level==levels[index] && base<index && base<prev.size() && levels[base]<level && prev[base].n==frameBits);
    const auto shift=readShift(r,e.mode==SpanningGuide);
    if(shift) require(base+1<index && base+1<prev.size() && levels[base+1]<level);
    awaitReference(ready,base);
    if(shift) awaitReference(ready,base+1);
    Bytes scratch;
    auto ref=Tape::read(borrowWindow(prev,base,shift,scratch).v,0,frameBits);
    auto x=restoreGuided(e.body,ref,base,level,shift);
    require(x.n==frameBits && x.crc()==e.crc);
    return x;
}
}
