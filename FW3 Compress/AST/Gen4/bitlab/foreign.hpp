#pragma once
#include "horizon.hpp"
#include "corridor.hpp"
#include <atomic>
namespace g4 {
inline Borrowed borrowWindow(std::span<const Borrowed> history,u32 base,u32 shift,Bytes &scratch) {
    constexpr u32 size=byteCount(frameBits);
    require(base<history.size() && history[base].n==frameBits);
    if(!shift) return history[base];
    require(shift<(1u<<shiftBits) && base+1<history.size() && history[base+1].n==frameBits);
    scratch.resize(size);
    const u32 cut=shift*8;
    std::memcpy(scratch.data(),history[base].v.data()+cut,size-cut);
    std::memcpy(scratch.data()+size-cut,history[base+1].v.data(),cut);
    return Borrowed(scratch);
}
inline u32 readShift(Reader &r,bool across) {
    if(!across) return 0;
    const u32 n=r.get(shiftBits);require(n);return n;
}
// Follow several possible edit sequences with a separate, already decoded
// frame as the dictionary. Only a chosen reference needs a record.
// No search descriptor is sent.
struct Trail {
    u32 first=0,count=0;
    std::array<u32,tracks> q{};
};
inline Trail trajectory(const SideMap &m) {
    int score=0,best=0;
    u32 begin=0;
    Trail v;
    auto close=[&](u32 left,u32 right) {
        const auto &a=m.tile[left],&b=m.tile[right];
        return a.score>=1850 && b.score>=1850 && diff(a.q+1024,b.q)<=96;
    };
    auto useful=[&](u32 i){return (i && close(i-1,i)) || (i+1<tracks && close(i,i+1));};
    for(u32 i=0;i<tracks;++i) {
        score+=useful(i)?2:-3;
        if(score<0) {score=0;begin=i+1;}
        if(score>best) {best=score;v.first=begin;v.count=i+1-begin;}
    }
    if(best<24) return {};
    for(u32 k=0;k<v.count;++k) {
        const u32 i=v.first+k;
        if(useful(i)) v.q[k]=m.tile[i].q;
        else {require(k);v.q[k]=std::min(v.q[k-1]+1024,frameBits-1024);}
        require(v.q[k]<=frameBits-1024);
    }
    return v;
}
struct OtherBits {
    const Borrowed &ref;
    struct Target {
        const Tape &v;
        u64 operator[](u32 k) const {return v.w[k-frameBits/64];}
    } w;
    Tape *output=nullptr;
    u64 at(u32 q) const {return ref.at(q);}
    void put(u32 v,u32 n) {output->put(v,n);}
};
template<bool encode,bool accelerated=true,class IO>
inline void otherTrack(IO &io,OtherBits &view,const Trail &v,u32 id,u32 i,u32 amount=1024) {
    const Arc a{v.q[i],frameBits+(v.first+i)*1024,amount,id};
    sector<16,encode,accelerated>(io,view,a);
}
inline u32 chooseOther(const Tape &x,const Borrowed &ref,const Trail &v) {
    OtherBits view{ref,{x}};
    const u32 n=std::min(12u,v.count);
    u64 cost=UINT64_MAX;
    u32 choice=0;
    Decisions io;io.events.reserve(n*96);
    for(u32 id=0;id<std::size(clouds);++id) {
        io.events.clear();
        for(u32 k=0;k<n;++k) otherTrack<true>(io,view,v,id,(2*k+1)*v.count/(2*n),96);
        WriterANS w(u32(io.events.size()));
        for(auto p=io.events.rbegin();p!=io.events.rend();++p) w.push(*p>>probBits,*p&(scale-1));
        const u64 c=(u64(w.stack.n)<<32)|w.x;
        if(c<cost) {choice=id;cost=c;}
    }
    return choice;
}
template<bool accelerated=true>
inline Tape foreignCode(const Tape &x,const Borrowed &ref,u32 base,u32 level,const Trail &v,u32 id,u32 shift=0) {
    require(x.n==frameBits && ref.n==frameBits && v.count && v.count<=tracks && v.first<=tracks-v.count);
    require(level>=1 && level<=2 && base<groupCap && id<std::size(clouds));
    Tape b(frameBits);
    b.put(level-1,1);b.put(base,G4_WINDOW);
    if(shift) {require(shift<(1u<<shiftBits));b.put(shift,shiftBits);}
    b.put(v.first,9);b.put(v.count-1,9);b.put(id,4);
    for(u32 k=0;k<v.count;++k) {
        require(v.q[k]<=frameBits-1024);
        if(!k) b.put(v.q[0],19);
        else b.gamma(zig(std::min(v.q[k-1]+1024,frameBits-1024),v.q[k])+1);
    }
    b.append(x,0,v.first*1024);
    const u32 end=(v.first+v.count)*1024;
    b.append(x,end,x.n-end);
    OtherBits view{ref,{x}};
    Decisions io;io.events.reserve(v.count*1024);
    for(u32 i=0;i<v.count;++i) otherTrack<true,accelerated>(io,view,v,id,i);
    io.finish(b);return b;
}
inline void awaitReference(const std::atomic<u32> *state,u32 base) {
    if(!state) return;
    const auto &s=state[base];
    s.wait(0,std::memory_order_acquire);
    require(s.load(std::memory_order_acquire)==1);
}
template<bool accelerated=true>
inline Tape undoForeign(const Envelope &e,u32 index,std::span<const Borrowed> prev,
                        std::span<const u32> levels,const std::atomic<u32> *ready) {
    require(e.n==frameBits && index<groupCap && index<levels.size());
    Reader r{e.body};
    const u32 level=1+r.get(1),base=r.get(G4_WINDOW);
    require(level==levels[index] && base<index && base<prev.size() && levels[base]<level && prev[base].n==frameBits);
    const auto shift=readShift(r,e.mode==Spanning);
    if(shift) require(base+1<index && base+1<prev.size() && levels[base+1]<level);
    Trail v;
    v.first=r.get(9);v.count=1+r.get(9);
    const u32 id=r.get(4);
    require(v.first+v.count<=tracks && id<std::size(clouds));
    for(u32 k=0;k<v.count;++k) {
        v.q[k]=k?zag(std::min(v.q[k-1]+1024,frameBits-1024),r.gamma()-1):r.get(19);
        require(v.q[k]<=frameBits-1024);
    }
    const u32 tail=frameBits-(v.first+v.count)*1024;
    Tape out(frameBits);r.emit(out,v.first*1024);
    const auto at=r.p;require(tail<=e.body.n-r.p);r.p+=tail;
    Restore io(r);
    awaitReference(ready,base);
    if(shift) awaitReference(ready,base+1);
    Bytes scratch;
    const auto ref=borrowWindow(prev,base,shift,scratch);
    OtherBits view{ref,{out},&out};
    for(u32 i=0;i<v.count;++i) otherTrack<false,accelerated>(io,view,v,id,i);
    io.ans.finish(r);out.append(e.body,at,tail);
    require(out.n==frameBits && out.crc()==e.crc);
    return out;
}
}
