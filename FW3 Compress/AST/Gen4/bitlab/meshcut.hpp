#pragma once
#include "compact.hpp"
#include "plan.hpp"
namespace g4 {
// Long exact islands can be lifted out before estimating the state of
// high-entropy bits. Put them back in source order, including overlap.
struct Island {u32 pos,dist,size;};
inline Tape patchMesh(const Tape &x,const Plan &plan,u32 id,u32 &mode) {
    std::vector<Island> refs;
    u32 j=0,pos=0,removed=0;
    auto mark=[&](u32 d,u32 n) {
        if(n>=96) {refs.push_back({pos,d,n});removed+=n;}
        pos+=n;
    };
    for(auto &m:plan.phrases) {
        pos+=m.literal;
        u32 d=m.distance;
        mark(d,m.length);
        while(j<m.stop) {
            const auto &s=plan.steps[j++];
            pos+=s.b;d+=s.b;d-=s.a;mark(d,s.same);
        }
    }
    require(pos==x.n && removed<=x.n);
    if(refs.empty() || removed<=refs.size()*64+128) {
        mode=Mesh;return mesh(x,id);
    }
    Tape tail(x.n-removed);
    Tape b(x.n);b.gamma(u32(refs.size()));
    pos=0;
    for(auto s:refs) {
        b.gamma(s.pos-pos+1);b.put(s.dist-1,19);b.gamma(s.size-95);
        tail.append(x,pos,s.pos-pos);
        pos=s.pos+s.size;
    }
    tail.append(x,pos,x.n-pos);
    require(tail.n==x.n-removed);
    auto v=mesh(tail,id);
    b.append(v,0,v.n);mode=PatchMesh;return b;
}
inline Tape undoPatchMesh(const Envelope &e) {
    Reader r{e.body};
    const u32 count=r.gamma();
    require(count<=e.n/96);
    std::vector<Island> refs(count);
    u32 end=0,removed=0;
    for(auto &s:refs) {
        s.pos=end+r.gamma()-1;s.dist=r.get(19)+1;s.size=95+r.gamma();
        require(s.pos<=e.n && s.dist<=s.pos && s.size<=e.n-s.pos);
        end=s.pos+s.size;removed+=s.size;
    }
    Tape b(e.body.n-r.p);
    r.emit(b,e.body.n-r.p);
    const auto tail=undoMesh({Mesh,e.n-removed,0,std::move(b)});
    Tape out(e.n);u32 used=0;
    for(auto s:refs) {
        const u32 gap=s.pos-out.n;
        require(gap<=tail.n-used);
        out.append(tail,used,gap);out.copy(s.dist,s.size);
        used+=gap;
    }
    out.append(tail,used,tail.n-used);require(out.n==e.n);
    return out;
}
}
