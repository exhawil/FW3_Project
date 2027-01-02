#pragma once
#include "fields.hpp"
#include "plan.hpp"
#include "scripts.hpp"
#include "literal.hpp"
#include "blend.hpp"
#include <memory>
namespace g4 {
enum Channels : u32 { Refs=1, Edits=2, Residue=4 };
struct State {
    Positions refs;
    Answers edits;
    u32 editsInPhrase=0;
    u32 tail=0;
    u32 flags() const {return 4112+std::min(editsInPhrase,3u);}
    u32 residual(u32 j) const {return 4128+std::min(j,7u)*16+tail;}
};
inline Tape weave(const Tape &x,const Plan &plan,u32 options,bool shortHeads=false,u32 mask=0,ScriptStats *stat=nullptr,u32 law=0) {
    Decisions io;
    std::unique_ptr<VirtualPrefix> hints;
    std::unique_ptr<Blend> blend;
    if(law>=16) {require(law<16+std::size(tiers));blend=std::make_unique<Blend>(law-16);}
    else if(law) hints=std::make_unique<VirtualPrefix>(law);
    std::unique_ptr<ScriptBook> dict;
    if(mask) dict=std::make_unique<ScriptBook>();
    State state;
    Tape raw(x.n);
#if defined(G4_PREFIX_FAST)
    io.events.reserve(law?x.n+512:x.n/2);
#else
    io.events.reserve(x.n/2);
#endif
    u32 p=0,j=0;
    for(const Phrase &m:plan.phrases) {
        number(io,17,m.literal);
        u32 d=m.distance?reference(io,state.refs,options&Refs,m.distance):0;
        if(blend) blend->code<true>(io,x,p,m.literal,m.distance);
        else if(hints) hints->send(io,x,p,m.literal,m.distance);
        else raw.append(x,p,m.literal);
        p+=m.literal;
        if(!m.distance) break;
        if(shortHeads && io.bit(4101,m.length<32)) number(io,19,m.length-12);
        else number(io,18,m.length-32);
        p+=m.length;
        if(dict) dict->start(m.length,d);
        state.editsInPhrase=0;
        for(;j<m.stop;++j) {
            io.bit(state.flags(),1);
            const Step s=dict?dict->apply(io,state.edits,options&Edits,mask,p-d,plan.steps[j])
                             :answer(io,state.edits,options&Edits,plan.steps[j]);
            ++state.editsInPhrase;
            if(s.b>1) {
                if(options&Residue) {
                    const u64 delta=x.at(p+1)^x.at(p-d+1);
                    for(u32 k=0;k<s.b-1;++k) {
                        const u32 z=io.bit(state.residual(k),u32(delta>>k)&1);
                        state.tail=((state.tail<<1)|z)&15;
                    }
                } else raw.append(x,p+1,s.b-1);
            }
            d+=s.b;d-=s.a;
            p+=s.span();
        }
        if(p<x.n) io.bit(state.flags(),0);
        if(options&Refs) state.refs.move(d);
        if(hints) hints->prevDistance=d;
        if(blend) blend->prevDistance=d;
    }
    require(p==x.n);
    Tape packet(x.n);
    if(law) packet.put(law,4);
    if(dict || law) {
        packet.put(mask,6);packet.put(shortHeads,1);
        if(stat && dict) *stat=dict->stats;
    }
    packet.put(options,3);
    packet.put(raw.n,20);
    packet.append(raw,0,raw.n);
    io.finish(packet);
    return packet;
}
inline Tape unweave(const Envelope &e) {
    Reader raw{e.body};
    const u32 law=e.mode==Blended?16+raw.get(4):e.mode==Joined?raw.get(4):0;
    require(law<16+std::size(tiers));
    require(e.mode!=Joined || law!=0);
    const u32 mask=e.mode==Script || law?raw.get(6):0;
    require(e.mode!=Script || mask!=0);
    const bool shortHeads=mask || law?raw.get(1)!=0:e.mode==ScoutWeave;
    std::unique_ptr<VirtualPrefix> hints;
    std::unique_ptr<Blend> blend;
    if(law>=16) blend=std::make_unique<Blend>(law-16);
    else if(law) hints=std::make_unique<VirtualPrefix>(law);
    std::unique_ptr<ScriptBook> dict;
    if(mask) dict=std::make_unique<ScriptBook>();
    const u32 options=raw.get(3),n=raw.get(20);
    require(n<=e.body.n-raw.p);
    const u32 boundary=raw.p+n;
    Reader control{e.body,boundary};
    Restore io(control);
    State state;
    Tape x(e.n);
    while(x.n<e.n) {
        const u32 length=number(io,17);
        require(length<=e.n-x.n);
        u32 d=length==e.n-x.n?0:reference(io,state.refs,options&Refs);
        if(blend) blend->code<false>(io,x,x.n,length,d);
        else if(hints) hints->receive(io,x,length,d);
        else {require(length<=boundary-raw.p);raw.emit(x,length);}
        if(x.n==e.n) break;
        const u32 m=shortHeads && io.bit(4101,0)?12+number(io,19):32+number(io,18);
        require(m<=e.n-x.n);
        x.copy(d,m);
        if(dict) dict->start(m,d);
        state.editsInPhrase=0;
        while(x.n<e.n && io.bit(state.flags(),0)) {
            const Step s=dict?dict->apply(io,state.edits,options&Edits,mask,x.n-d)
                             :answer(io,state.edits,options&Edits);
            require(s.span()<=e.n-x.n && s.a<d+s.b);
            ++state.editsInPhrase;
            const u32 src=x.n-d;
            const u32 v=1^u32(x.at(src)&1);
            if(s.b) {
                x.put(v,1);
                if(options&Residue) {
                    for(u32 k=0;k<s.b-1;++k) {
                        const u32 z=io.bit(state.residual(k),0);
                        x.put(z^x.at(x.n-d),1);
                        state.tail=((state.tail<<1)|z)&15;
                    }
                } else if(s.b>1) {
                    require(s.b-1<=boundary-raw.p);
                    raw.emit(x,s.b-1);
                }
            } else require((x.at(src+s.a)&1)==v);
            d+=s.b;d-=s.a;
            x.copy(d,s.same);
        }
        if(options&Refs) state.refs.move(d);
        if(hints) hints->prevDistance=d;
        if(blend) blend->prevDistance=d;
    }
    require(raw.p==boundary);
    io.ans.finish(control);
    return x;
}
} // namespace g4
