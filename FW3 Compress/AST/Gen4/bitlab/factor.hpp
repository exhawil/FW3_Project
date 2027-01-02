#pragma once
#include "outside.hpp"
#include "ledger.hpp"
#include "bridge.hpp"
#include <atomic>
namespace g4 {
constexpr u32 maxLevel=2;
// Select dictionary roots for the whole group. Each saved strip contributes
// only if the reader can restore its source in a strictly earlier wave.
inline std::vector<u32> assign(std::span<const OutsidePlan> graph,u32 threshold) {
    const u32 n=u32(graph.size());
    require(n && n<=groupCap && threshold>=96);
    struct Edge {u32 other,cost;};
    std::vector<std::vector<Edge>> edges(n);
    std::vector<u32> level(n),weight(n),touched;
    for(u32 i=0;i<n;++i) {
        level[i]=(maxLevel+1)*i/n;
        const u32 minimum=std::max(threshold,graph[i].limit);
        for(const auto &s:graph[i].path) if(s.len>=minimum) {
            const u32 j=u32(s.source/frameBits);
            require(j<i);
            if(!weight[j]) touched.push_back(j);
            weight[j]+=s.len-minimum*2/3;
        }
        for(u32 j:touched) {
            edges[i].push_back({j,weight[j]});
            edges[j].push_back({i,weight[j]});
            weight[j]=0;
        }
        touched.clear();
    }
    for(u32 pass=0;pass<8;++pass) {
        bool moved=false;
        for(u32 k=0;k<n;++k) {
            const u32 i=pass%2?n-1-k:k;
            u64 gain[maxLevel+1]{};
            for(auto [j,cost]:edges[i]) {
                for(u32 h=0;h<=maxLevel;++h)
                    if(j<i?level[j]<h:level[j]>h) gain[h]+=cost;
            }
            const u32 best=u32(std::max_element(gain,gain+maxLevel+1)-gain);
            moved|=best!=level[i];level[i]=best;
        }
        if(!moved) break;
    }
    return level;
}
struct Removal {
    u32 tier=0;
    std::vector<Strip> pieces;
    Tape rest;
};
inline Removal removeStrips(const Tape &x,const OutsidePlan &p,
                           std::span<const u32> levels,u32 i,u32 minimum) {
    Removal r;
    minimum=std::max(minimum,p.limit);
    u32 cursor=0,cut=0;
    for(const Strip &s:p.path) {
        if(s.len<minimum || levels[s.source/frameBits]>=levels[i]) continue;
        auto piece=s;
#if defined(G4_INTACT)
        if(p.pitch) {
            piece.len-=piece.len%p.pitch;
            if(piece.len<96) continue;
        }
#endif
        r.pieces.push_back(piece);
        cut+=piece.len;
    }
    if(r.pieces.empty()) {r.rest=x;return r;}
    r.tier=levels[i];
    r.rest=Tape(x.n-cut);
    for(const auto &s:r.pieces) {
        require(s.pos>=cursor && s.pos+s.len<=x.n);
        r.rest.append(x,cursor,s.pos-cursor);
        cursor=s.pos+s.len;
    }
    r.rest.append(x,cursor,x.n-cursor);
    require(r.rest.n==x.n-cut);
    return r;
}
inline Tape wrap(const Removal &r,u32 mode,const Tape &inner,bool *ledger=nullptr) {
    require(r.tier>=1 && r.tier<=maxLevel && !r.pieces.empty() && mode<Mirrored && mode!=External && mode!=Ledger);
    Tape b(inner.n+64+u32(r.pieces.size())*48);
    b.put(r.tier-1,1);
    b.put(mode>=16?u32(External):mode,4);
    if(mode>=16) b.put(mode-16,3);
    b.put(r.rest.n,20);
    b.gamma(u32(r.pieces.size()));
    const u32 header=b.n;
    u32 end=0;
    for(auto &s:r.pieces) {
        b.gamma(s.pos-end+1);
        b.put(s.source,extBits);
        b.gamma(s.len-95);
        end=s.pos+s.len;
    }
    if(ledger && r.pieces.size()>=3) {
        const auto meta=writeLedger(r.pieces);
        if(meta.n+20<b.n-header) {
            *ledger=true;
            Tape packed(header+meta.n+20+inner.n);
            packed.append(b,0,header);packed.put(meta.n,20);
            packed.append(meta,0,meta.n);
            b=std::move(packed);
        }
    }
    b.append(inner,0,inner.n);
    return b;
}
template<class Source> inline Tape uncut(Envelope &e,u32 index,std::span<Source> earlier,std::span<const u32> levels,
                                        const std::atomic<u32> *ready=nullptr) {
    Reader r{e.body};
    const u32 tier=1+r.get(1),tag=r.get(4);
    const u32 mode=tag==External?16+r.get(3):tag,size=r.get(20);
    require(index<levels.size() && tier==levels[index] && size<=e.n && index<groupCap);
    const u32 count=r.gamma();
    require(count<=(e.n-size)/96);
    std::vector<Strip> v;
    if(e.mode==Ledger) v=readLedger(r,count);
    else v.resize(count);
    u32 end=0,missing=0;
    for(u32 j=0;j<count;++j) {
        if(e.mode!=Ledger) {
            const u32 gap=r.gamma()-1;
            const auto source=readAddress(r);
            const u32 len=95+r.gamma();
            v[j]={end+gap,source,len};
        }
        const auto [position,source,len]=v[j];
        const u32 base=u32(source/frameBits),pos=u32(source%frameBits);
        require(base<index && base<earlier.size() && levels[base]<tier);
        require(pos+len<=earlier[base].n && end<=position && position+len<=e.n);
        end=position+len;missing+=len;
    }
    require(missing==e.n-size && e.body.n-r.p<=size);
    Envelope inner{mode,size,0,Tape(size)};
    r.emit(inner.body,e.body.n-r.p);
    Tape rest;
    if(mode==Raw) {require(inner.body.n==size);rest=std::move(inner.body);}
    else if(mode==Synthetic) rest=restoreVotes(inner);
    else if(mode==Echo) rest=undoEcho(inner);
    else if(mode==Cursors) rest=undoEcho(inner,true);
    else if(mode==Trust) rest=undoTrusted<3>(inner);
    else if(mode==HistTrust) rest=undoTrusted<7>(inner);
    else if(mode==Mesh) rest=undoMesh(inner);
    else if(mode==PatchMesh) rest=undoPatchMesh(inner);
    else if(mode==Lifted) rest=undoLift(inner);
    else if(mode==Vocab) rest=decodeAlphabet(inner);
    else {
        require(mode==Weave || mode==ScoutWeave || mode==Script || mode==Joined || mode==Blended);
        rest=unweave(inner);
    }
    Tape x(e.n);
    u32 pos=0;
    for(const auto &s:v) {
        const u32 gap=s.pos-x.n;
        x.append(rest,pos,gap);
        pos+=gap;
#if defined(G4_READY)
        if(ready) {
            const auto &signal=ready[s.source/frameBits];
            if(signal.load(std::memory_order_acquire)!=1) {
                signal.wait(0,std::memory_order_acquire);
                require(signal.load(std::memory_order_acquire)==1);
            }
        }
#else
        (void)ready;
#endif
        x.append(earlier[s.source/frameBits],u32(s.source%frameBits),s.len);
    }
    x.append(rest,pos,size-pos);
    require(x.n==e.n && x.crc()==e.crc);
    return x;
}
} // namespace g4
