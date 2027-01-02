#pragma once
#include "foreign.hpp"
#include "blend.hpp"
namespace g4 {
struct TiledPath {
    std::vector<u32> q;
    u32 zone=0,begin=0;
};
#if defined(G4_TRELLIS)
// Paths with the same displacement merge. For each tile retain the best
// incoming edge from a matching, nearby or arbitrary predecessor.
inline TiledPath leastChanges(const Tape &x,const Tape &ref,const Trail &v,u32 zone) {
    constexpr u32 radius=16,states=2*radius+1;
    constexpr u32 change=G4_TRELLIS,adjacent=(change+1)/2;
    static_assert(change>0 && change<256);
    TiledPath path;
    path.zone=zone;path.begin=v.first*1024;
    const u32 n=v.count*1024/zone;
    std::vector<std::array<u8,states>> back(n);
    std::vector<u32> base(n);
    std::array<u32,states> prev{},next{};
    u32 best=0,bestId=0;
    for(u32 j=0;j<n;++j) {
        const u32 p=path.begin+j*zone;
        const u32 q0=v.q[j*zone/1024]+((j*zone)&1023);
        const u32 q=base[j]=std::clamp(q0,radius,frameBits-zone-radius)-radius;
        const int delta=j?int(q)-int(zone)-int(base[j-1]):0;
        const auto value=x.at(p);
        u32 cost=UINT32_MAX,who=0;
        for(u32 i=0;i<states;++i) {
            const int k=int(i)+delta;
            u32 h=best+change,a=bestId;
            if(u32(k)<states && prev[k]<h) {h=prev[k];a=u32(k);}
            if(u32(k-1)<states && prev[k-1]+adjacent<h) {h=prev[k-1]+adjacent;a=u32(k-1);}
            if(u32(k+1)<states && prev[k+1]+adjacent<h) {h=prev[k+1]+adjacent;a=u32(k+1);}
            back[j][i]=u8(a);
            u32 d=std::popcount((value^ref.at(q+i))&lo(std::min(64u,zone)));
            for(u32 k=64;k<zone;k+=64) d+=std::popcount(x.at(p+k)^ref.at(q+i+k));
            next[i]=h+d;
            if(next[i]<cost) {cost=next[i];who=i;}
        }
        best=cost;bestId=who;prev=next;
    }
    path.q.resize(n);
    for(u32 k=n;k>0;--k) {
        path.q[k-1]=base[k-1]+bestId;
        bestId=back[k-1][bestId];
    }
    return path;
}
#endif
inline TiledPath traceWalk(const Tape &x,const Tape &ref,const Trail &v,u32 zone) {
    require(zone>=8 && zone<=1024 && std::has_single_bit(zone));
#if defined(G4_TRELLIS)
    return leastChanges(x,ref,v,zone);
#else
    TiledPath path;path.zone=zone;path.begin=v.first*1024;
    for(u32 j=0;j<v.count;++j) {
        for(u32 i=0;i<1024;i+=zone) {
            const u32 p=(v.first+j)*1024+i,center=v.q[j]+i;
            u32 low=zone+64,best=center;
            for(u32 q=center>24?center-24:0;q<=center+24 && q+zone<=ref.n;++q) {
                u32 d=0;
                for(u32 k=0;k<zone;k+=64)
                    d+=std::popcount((x.at(p+k)^ref.at(q+k))&lo(std::min(64u,zone-k)));
                const auto expected=path.q.empty()?center:path.q.back()+zone;
                const u32 cost=d+gammaBits(1+zig(expected,q))/2;
                if(cost<low) {low=cost;best=q;}
            }
            path.q.push_back(best);
        }
    }
    return path;
#endif
}
inline u32 advance(u32 last,u32 zone) {return std::min(frameBits-zone,last+zone);}
#if defined(G4_DPATH)
inline TiledPath readDevicePath(const SideMap &m,const Trail &trail) {
    TiledPath path;
    path.zone=16;path.begin=trail.first*1024;
    path.q.resize(trail.count*64);
    for(u32 k=0;k<trail.count;++k) {
        const auto at=trail.first+k;
        const auto q=trail.q[k];
        const auto base=std::clamp(q,16u,frameBits-1024-15)-16;
        for(u32 j=0;j<64;++j) {
            const auto lane=m.lane[at][j];
            require(lane<32);
            const u32 start=m.tile[at].score && q==m.tile[at].q?base+lane:q;
            path.q[k*64+j]=start+j*16;
        }
    }
    return path;
}
#endif
template<class IO> inline void offsets(IO &io,u32 *a,u32 n,u32 width) {
    constexpr bool writing=std::is_same_v<IO,Decisions>;
    u32 recent=0,zero=0,old=0;
    for(u32 i=1;i<n;++i) {
        const u32 base=advance(a[i-1],width);
        const u32 step=writing?zig(base,a[i]):0;
        const u32 k=std::min(zero,7u)*8+(recent&7);
        const bool move=io.bit(k,step!=0);
        u32 change=0;
        if(move) {
            const u32 value=(step+1)/2;
            const u32 size=number(io,2+std::min(6u,old>>1),value-1);
            require(size<frameBits);
            const u32 sign=io.bit(80+std::min(size,15u)*4+(old&3),step&1);
            change=2*(size+1)-sign;
            old=change;
        }
        if constexpr(!writing) {a[i]=zag(base,change);require(a[i]<=frameBits-width);}
        recent=(recent<<1)|move;zero=move?0:zero+1;
    }
}
inline Tape walkHeader(const Tape &x,const TiledPath &path,u32 id,u32 ref,u32 level,u32 shift=0) {
    require(level>=1 && level<=2 && ref<groupCap && id<16 && !path.q.empty());
    const u32 n=u32(path.q.size()),width=path.zone;
    const u32 end=path.begin+n*width;
    require(x.n==frameBits && end<=x.n && end%1024==0 && path.begin%1024==0);
    Tape b(x.n);
    b.put(level-1,1);b.put(ref,G4_WINDOW);
    if(shift) {require(shift<(1u<<shiftBits));b.put(shift,shiftBits);}
    b.put(path.begin/1024,9);
    b.put(n*width/1024-1,9);b.put(std::countr_zero(width)-3,3);b.put(id,4);
    b.put(path.q[0],19);
#if defined(G4_OFFSET)
    b.put(1,1);
    Tape payload;
    Decisions io;
    auto q=path.q;
    offsets(io,q.data(),n,width);
    io.finish(payload);
    require(payload.n<(1u<<22));
    b.put(payload.n,22);b.append(payload,0,payload.n);
#else
    b.put(0,1);
    for(u32 j=1;j<n;++j) {
        b.gamma(1+zig(advance(path.q[j-1],width),path.q[j]));
    }
#endif
    b.append(x,0,path.begin);b.append(x,end,x.n-end);
    return b;
}
inline TiledPath walkRead(Reader &r,u32 &id) {
    TiledPath p;
    p.begin=1024*r.get(9);
    const u32 size=1024*(1+r.get(9));
    p.zone=1u<<(3+r.get(3));id=r.get(4);
    require(p.zone<=1024 && p.begin+size<=frameBits);
    p.q.resize(size/p.zone);
    p.q[0]=r.get(19);require(p.q[0]<=frameBits-p.zone);
    if(r.get(1)) {
        const u32 bits=r.get(22);
        Tape payload;r.emit(payload,bits);Reader src{payload};
        Restore io(src);
        offsets(io,p.q.data(),u32(p.q.size()),p.zone);
        io.ans.finish(src);
    } else {
        for(u32 j=1;j<p.q.size();++j) {
            p.q[j]=zag(advance(p.q[j-1],p.zone),r.gamma()-1);
            require(p.q[j]<=frameBits-p.zone);
        }
    }
    return p;
}
struct Correction {
    u32 history=0,base=0,refbits=0,copies=0,mode;
    std::vector<Vote> stats;
    explicit Correction(u32 kind):mode(kind),stats(1<<18) {}
    template<bool enc,class IO> u32 next(IO &io,u32 future,u32 in) {
        const u32 same=std::min(copies,15u);
        const u32 r=future&1;
        const u32 key=((refbits&63)<<7)|(future&127);
        const u32 h=history&255;
        auto &a=stats[same];
        auto &b=stats[16+h];
        auto &l=stats[272+key];
        auto &c=stats[8464+((h&31)<<11)+(key&2047)];
        auto &d=stats[74000+(history&65535)];
        auto &e=stats[140000+((same<<6)|(refbits&63))*64+(future&63)];
        u32 z;
        switch(mode) {
            case 0:z=b.adjust(a.adjust(scale/2,4),8);break;
            case 1:z=d.adjust(b.adjust(a.adjust(scale/2,4),8),16);break;
            case 2:z=l.adjust(a.adjust(scale/2,4),16);break;
            case 3:z=c.adjust(b.adjust(a.adjust(scale/2,4),8),16);break;
            case 4:z=e.adjust(b.adjust(a.adjust(scale/2,4),8),16);break;
            case 5:z=d.adjust(e.adjust(b.adjust(a.adjust(scale/2,4),8),16),16);break;
            default:throw std::runtime_error("walk rule");
        }
        z=std::clamp(z,1u,scale-1);
        u32 diff;
        if constexpr(enc) {diff=in^r;io.events.push_back(u16(z+(diff<<probBits)));}
        else diff=io.ans.pop(z,io.r);
        a.add(diff);b.add(diff);l.add(diff);c.add(diff);d.add(diff);e.add(diff);
        history=(history<<1)|diff;refbits=(refbits<<1)|r;
        copies=diff?0:copies+1;
        return diff^r;
    }
};
template<bool enc,class IO> void patchWalk(IO &io,const TiledPath &p,const Tape &ref,
                                           const Tape &x,Tape &out,u32 id) {
    Correction u(id);
    u32 pos=p.begin;
    for(u32 q:p.q) {
        for(u32 k=0;k<p.zone;++k,++pos) {
            u32 in=0;
            if constexpr(enc) in=u32(x.w[pos>>6]>>(pos&63))&1;
            const auto b=u.next<enc>(io,u32(ref.at(q+k)),in);
            if constexpr(!enc) out.put(b,1);
        }
    }
}
inline Tape packWalk(const Tape &x,const Tape &ref,const TiledPath &p,u32 id,u32 refId,u32 level) {
    auto b=walkHeader(x,p,id,refId,level);
    Decisions io;io.events.reserve(p.q.size()*p.zone);
    Tape empty;
    patchWalk<true>(io,p,ref,x,empty,id);io.finish(b);return b;
}
inline Tape unpackWalk(const Tape &b,const Tape &ref,u32 refId,u32 level) {
    Reader r{b};
    require(r.get(1)+1==level && r.get(G4_WINDOW)==refId);
    u32 id=0;
    const auto path=walkRead(r,id);
    Tape out(frameBits);
    r.emit(out,path.begin);
    const auto at=r.p,tail=frameBits-path.begin-u32(path.q.size())*path.zone;
    require(tail<=r.t.n-r.p);r.p+=tail;
    Restore io(r);
    patchWalk<false>(io,path,ref,out,out,id);io.ans.finish(r);
    out.append(b,at,tail);
    return out;
}
}
