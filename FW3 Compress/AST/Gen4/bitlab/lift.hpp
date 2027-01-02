#pragma once
#include "fields.hpp"
namespace g4 {
struct Lift {
    u32 w=0,phase=0,lag=0,kind=0;
    bool valid() const {return w>=2 && w<=32 && phase<w && lag>=1 && lag<=4 && kind<3;}
    u32 prefix() const {return phase+w*lag*(kind==2?2:1);}
};
struct LiftRank {Lift rule;float cost;};
struct LiftSet {LiftRank best[12];};
inline bool suitableLift(const Tape &x) {
    if(x.n<8192) return false;
    for(u32 d=2;d<=128;++d) {
        u32 changes=0;
        for(u32 k=0;k<48;++k) {
            const u32 p=k*(x.n-192)/47;
            changes+=std::popcount(x.at(p)^x.at(p+d));
        }
        if(changes<1280) return true;
    }
    return false;
}
#if defined(G4_GPU)
void rankLift(std::span<const Tape> x,LiftSet *out);
template<class Jobs> inline void learnLifts(std::span<Tape> x,Jobs tasks) {
    std::vector<Tape> group;
    std::vector<u32> idx;
    for(u32 i=0;i<x.size();++i) if(tasks[i].explore) {
        group.push_back(std::move(x[i]));idx.push_back(i);
    }
    if(group.empty()) return;
    std::vector<LiftSet> ranks(group.size());
    rankLift(group,ranks.data());
    for(u32 k=0;k<idx.size();++k) {
        const u32 i=idx[k];
        x[i]=std::move(group[k]);
        LiftRank best{{},x[i].n*.92f};
        for(auto &entry:ranks[k].best) if(entry.cost<best.cost) best=entry;
        tasks[i].lift=best;
    }
}
#endif
#if defined(__CUDACC__)
#define G4_LIFT __host__ __device__ __forceinline__
#else
#define G4_LIFT inline
#endif
G4_LIFT u32 foldBits(u32 value,u32 a,u32 b,u32 w,u32 kind) {
    const u32 mask=0xffffffffu>>(32-w);
    if(!kind) return (value^a)&mask;
    const u32 d=(value-(kind==1?a:2*a-b))&mask;
    return ((d<<1)^(0u-(d>>(w-1))))&mask;
}
#undef G4_LIFT
inline u32 unfoldBits(u32 v,u32 a,u32 b,u32 kind) {
    if(!kind) return v^a;
    return ((v>>1)^(0u-(v&1)))+(kind==1?a:2*a-b);
}
template<class D> inline u32 describe(D &io,u32 prev,u32 width,u32 value=0) {
    const u32 bits=std::bit_width(width);
    u32 node=1;
    for(u32 i=bits;i--;) node=2*node+io.bit(64*prev+node,(value>>i)&1);
    return node-(1u<<bits);
}
inline Tape encodeLift(const Tape &x,Lift rule) {
    const auto [w,phase,lag,kind]=rule;
    require(rule.valid() && x.n>=rule.prefix());
    Tape out(x.n);out.put(w-1,5);out.put(phase,5);out.put(lag-1,2);out.put(kind,2);
    const u32 d=lag*w,start=rule.prefix(),tail=(x.n-start)%w;
    out.append(x,0,start);out.append(x,x.n-tail,tail);
    Decisions io;
    io.events.reserve((x.n/w)*std::bit_width(w));
    Tape residual(x.n);
    u32 prev=0;
    for(u32 pos=start;pos+w<=x.n;pos+=w) {
        const auto v=foldBits(u32(x.at(pos)),u32(x.at(pos-d)),kind==2?u32(x.at(pos-2*d)):0,w,kind);
        const u32 len=std::bit_width(v);
        describe(io,prev,w,len);prev=len;
        if(len>1) residual.put(v,len-1);
    }
    out.put(residual.n,20);out.append(residual,0,residual.n);
    io.finish(out);return out;
}
inline Tape undoLift(const Envelope &e) {
    Reader r{e.body};
    Lift rule{r.get(5)+1,r.get(5),r.get(2)+1,r.get(2)};
    require(rule.valid() && e.n>=rule.prefix());
    const auto [w,phase,lag,kind]=rule;
    const u32 d=lag*w,start=rule.prefix(),tail=(e.n-start)%w;
    Tape x(e.n);
    r.emit(x,start);const u32 end=r.get(tail),size=r.get(20);
    require(size<=e.body.n-r.p);
    const u32 boundary=r.p+size;
    Reader bits{e.body,boundary};
    Restore io(bits);u32 prev=0;
    while(x.n+w<=e.n) {
        const u32 len=describe(io,prev,w);
        require(len<=w && (len==0 || len-1<=boundary-r.p));
        const u32 v=len?(1u<<(len-1))|r.get(len-1):0;
        prev=len;
        x.put(unfoldBits(v,u32(x.at(x.n-d)),kind==2?u32(x.at(x.n-2*d)):0,kind),w);
    }
    x.put(end,tail);
    require(x.n==e.n && r.p==boundary);
    io.ans.finish(bits);return x;
}
}
