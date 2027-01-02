#pragma once
#include "finder.hpp"
#include "phase.hpp"
#include "dictionary.hpp"
#include "path.hpp"
#include "weave.hpp"
#include "alphabet.hpp"
#include "synthetic.hpp"
#include "echo.hpp"
#include "meshcut.hpp"
#include "lift.hpp"
#include "mirror.hpp"
#include "corridor.hpp"
#include "stencil.hpp"

namespace g4 {
struct Trace {
    u32 links=0,repairs=0,inserted=0,reused=0;
    u32 copied=0,literal=0;
};
constexpr u32 minPiece=16;
struct Piece {u32 distance=0,length=0;};
inline Piece repair(const Tape &x,u32 p,u32 d) {
    Piece best;
    if(p+minPiece>x.n || d<=1) return best;
    // Bits missing from the second occurrence are supplied by the first one.
    // Enumerate plausible splice points with one word of binary comparisons.
    const u64 want=x.at(p);
    const u32 cap=std::min(d-1,59u);
    const u64 a=x.at(p-d+1);
    u64 possible=lo(cap);
    for(u32 j=0;j<5;++j) possible&=(a>>j)^(0ull-(((want>>j)&1)^1));
    while(possible) {
        const u32 skip=1+std::countr_zero(possible);
        const u32 r=d-skip;
        const u32 len=prefix(x,p,p-r,x.n-p);
        if(len>=minPiece && len>best.length) best={r,len};
        possible&=possible-1;
    }
    return best;
}
inline u32 width(u32 p) {return std::bit_width(p-1);}
inline u32 signedCode(u32 old,u32 d) { return d<old?2*(old-d):2*(d-old)+1; }
inline void offset(Tape &out,u32 p,u32 d,u32 old,bool diff) {
    if(diff && old) {
        const u32 delta=signedCode(old,d);
        const bool small=gammaBits(delta)<width(p);
        out.put(small,1);
        if(small) {out.gamma(delta);return;}
    }
    out.put(d-1,width(p));
}
inline u32 offset(Reader &rd,u32 p,u32 old,bool diff) {
    require(p>0);
    if(diff && old && rd.get(1)) {
        const u32 z=rd.gamma();
        return (z&1)?old+z/2:old-z/2;
    }
    return 1+rd.get(width(p));
}
inline Tape encodeLinks(const Tape &x,const Index &ix,u32 mode,Trace &tr) {
    Tape body(x.n);
    const bool chain=mode==Bridge,diff=mode==Delta;
    u32 end=0,old=0;
    auto literal=[&](u32 start) {
        body.gamma(start-end+1);
        body.append(x,end,start-end);
        tr.literal+=start-end;
    };
    auto run=[&](u32 start,u32 d,u32 len) {
        literal(start);
        offset(body,start,d,old,diff);
        ++tr.links;
        for(;;) {
            body.gamma(len-minPiece+1);
            tr.copied+=len;
            old=d;
            end=start+len;
            if(!chain && !diff) break;
            if(end==x.n) break;
            const Piece r=repair(x,end,d);
            if(chain) body.put(r.length!=0,1);
            if(!r.length) break;
            const u32 skip=d-r.distance;
            if(chain) body.gamma(skip);
            else {
                body.gamma(1);
                offset(body,end,r.distance,d,true);
                ++tr.links;
            }
            ++tr.repairs;
            tr.inserted+=skip;
            d=r.distance;
            len=r.length;
            start=end;
        }
    };
    // Seed 0 and short periods require no sampled anchors.
    for(u32 d=1;d<=64 && d+32<=x.n;++d) {
        if((u32(x.at(0))^u32(x.at(d)))==0) {
            const u32 len=prefix(x,0,d,x.n-d);
            if(len>=48) {run(d,d,len);break;}
        }
    }
    for(u32 k=end>>6;k<wordCount(x.n);k=std::max(k+1,end>>6)) {
        u64 mask=ix.match[k];
        while(mask) {
            const u32 p=(k<<6)+std::countr_zero(mask);
            mask&=mask-1;
            if(p<end) continue;
            const u32 src=ix.first[slot(u32(x.at(p)))];
            const u32 d=p-src;
            const u32 back=suffix(x,src,p,std::min(src,p-end));
            const u32 start=p-back,len=back+prefix(x,p,src,x.n-p);
            if(len<=width(start)+gammaBits(len-minPiece+1)+gammaBits(start-end+1)+1 && len<44) continue;
            run(start,d,len);
            if(end>=(k+1)*64) break;
        }
    }
    if(end<x.n) literal(x.n);
    return body;
}

inline Tape decodeLinks(const Envelope &e) {
    Tape out(e.n);
    Reader r{e.body};
    u32 old=0;
    while(out.n<e.n) {
        const u32 len=r.gamma()-1;
        require(len<=e.n-out.n);
        r.emit(out,len);
        if(out.n==e.n) break;
        u32 d=offset(r,out.n,old,e.mode==Delta);
        for(;;) {
            const u32 take=r.gamma()+minPiece-1;
            require(take<=e.n-out.n);
            out.copy(d,take);
            old=d;
            if(out.n==e.n || e.mode!=Bridge || !r.get(1)) break;
            const u32 skip=r.gamma();
            require(skip<d && skip<=59);
            // Advance through the inserted reference bits without storing them.
            d-=skip;
        }
    }
    require(r.p==e.body.n);
    return out;
}
inline Packet links(const Tape &x,const Index &ix,u32 mode,Trace &tr) {
    Tape b=encodeLinks(x,ix,mode,tr);
    if(byteCount(b.n)>=byteCount(x.n)) {tr={};return seal(x,x,Raw);}
    return seal(x,b,mode);
}
inline Tape decode(View b) {
    auto e=open(b);
    Tape out;
    switch(e.mode) {
    case Raw: out=std::move(e.body);break;
    case Phase: out=decodePhase(e);break;
    case Predict: out=decodeDict(e);break;
    case Layers: out=decodePath(e);break;
    case Weave:case ScoutWeave:case Script:case Joined:case Blended: out=unweave(e);break;
    case Vocab: out=decodeAlphabet(e);break;
    case Synthetic: out=restoreVotes(e);break;
    case Echo: out=undoEcho(e);break;
    case Cursors: out=undoEcho(e,true);break;
    case Trust: out=undoTrusted<3>(e);break;
    case HistTrust: out=undoTrusted<7>(e);break;
    case Mesh: out=undoMesh(e);break;
    case PatchMesh: out=undoPatchMesh(e);break;
    case Lifted: out=undoLift(e);break;
    case Mirrored: out=undoMirrorMesh(e);break;
    case Tracked: out=undoRoute<16>(e);break;
    case Masked: out=undoStencil(e);break;
    case Exact:case Delta:case Bridge: out=decodeLinks(e);break;
    default: throw std::runtime_error("unknown G4 mode");
    }
    require(out.n==e.n && out.crc()==e.crc);
    return out;
}
} // namespace g4
