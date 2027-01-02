#pragma once
#include "weave.hpp"
namespace g4 {
constexpr u32 tapCount=128;
struct PairLaw {u32 a=1,b=1,truth=0;float gain=0;};
struct PairRank {PairLaw one,duo;};
#if defined(G4_GPU)
void pairSearch(std::span<const Tape> src,PairRank *dst);
#endif
enum Partition : u32 { Chronological, Agreement, Branches };
struct Answer {
    Tape bits;
    u32 count[4]{};
};
inline u32 tap(const Tape &x,u32 pos,u32 d) {
    return pos>=d?u32(x.w[(pos-d)>>6]>>((pos-d)&63))&1:0;
}
inline u32 bucketFor(u32 pair,u32 mode) {
    return mode==Branches?pair:mode==Agreement?u32(pair==1 || pair==2):0;
}
// The latent dictionary is reconstructed from previously restored positions.
// Equal votes produce a single proposed bit, unequal votes produce both bits.
// A branch either chooses which bit to remove or records a correction.
inline Answer synthesize(const Tape &x,PairLaw law,u32 mode) {
    Tape parts[4];
    for(u32 i=0;i<x.n;++i) {
        const u32 pair=tap(x,i,law.a)+2*tap(x,i,law.b);
        const u32 predicted=(law.truth>>pair)&1;
        parts[bucketFor(pair,mode)].put(x.at(i)^predicted,1);
    }
    Answer out{Tape(x.n)};
    for(u32 k=0;k<4;++k) {
        out.count[k]=parts[k].n;
        out.bits.append(parts[k],0,parts[k].n);
    }
    return out;
}
inline Tape mergeVotes(const Tape &answer,PairLaw law,u32 mode,const u32 *count) {
    require(law.a && law.a<=tapCount && law.b && law.b<=tapCount && mode<=Branches);
    u32 pos[4]{},end[4]{},total=0;
    for(u32 i=0;i<4;++i) {
        pos[i]=total;
        require(count[i]<=answer.n-total);
        total+=count[i];end[i]=total;
    }
    require(total==answer.n);
    Tape x(answer.n);
    while(x.n<answer.n) {
        const u32 pair=tap(x,x.n,law.a)+2*tap(x,x.n,law.b);
        const u32 j=bucketFor(pair,mode);
        require(pos[j]<end[j]);
        x.put((law.truth>>pair)^answer.at(pos[j]++),1);
    }
    return x;
}
inline Tape describe(PairLaw law,u32 mode,const Answer &answer,const Tape &body,u32 codec) {
    Tape dst(body.n+82);
    dst.put(law.a-1,7);dst.put(law.b-1,7);dst.put(law.truth,4);dst.put(mode,2);
    dst.put(codec,4);
    const u32 parts=1u<<mode;
    for(u32 k=1;k<parts;++k) dst.put(answer.count[k-1],20);
    dst.append(body,0,body.n);
    return dst;
}
// A direct answer stream avoids searching a near-random residual for phrases.
inline Tape directVotes(const Tape &x,PairLaw law) {
    Counts hist[4]{};
    u32 probability[4]{};
    Tape b(x.n);b.put(law.a-1,7);b.put(law.b-1,7);b.put(law.truth,4);
    b.put(Chronological,2);b.put(Raw,4);
    for(u32 i=0;i<x.n;++i) {
        const u32 pair=tap(x,i,law.a)+2*tap(x,i,law.b);
        const u32 bit=(u32(x.at(i))^(law.truth>>pair))&1;
        ++hist[pair].n;hist[pair].zero+=1-bit;
    }
    for(u32 k=0;k<4;++k) {
        probability[k]=freq(hist[k]);b.put(probability[k],probBits);
    }
    WriterANS coder(x.n);
    for(u32 i=x.n;i;) {
        --i;
        const u32 pair=tap(x,i,law.a)+2*tap(x,i,law.b);
        coder.push((u32(x.at(i))^(law.truth>>pair))&1,probability[pair]);
    }
    coder.finish(b);
    return b;
}
inline Tape restoreVotes(const Envelope &e) {
    Reader r{e.body};
    PairLaw law{r.get(7)+1,r.get(7)+1,r.get(4)};
    const u32 mode=r.get(2),codec=r.get(4);
    if(codec==Raw) {
        require(mode==Chronological);
        u32 probability[4];
        for(auto &p:probability) {p=r.get(probBits);require(p!=0);}
        ReaderANS decoder(r);
        Tape out(e.n);
        while(out.n<e.n) {
            const u32 pair=tap(out,out.n,law.a)+2*tap(out,out.n,law.b);
            out.put(decoder.pop(probability[pair],r)^(law.truth>>pair),1);
        }
        decoder.finish(r);return out;
    }
    require(mode<=Branches && (codec==Script || codec==Joined || codec==Blended));
    const u32 parts=1u<<mode;
    u32 count[4]{},left=e.n;
    for(u32 k=1;k<parts;++k) {
        count[k-1]=r.get(20);
        require(count[k-1]<=left);left-=count[k-1];
    }
    count[parts-1]=left;
    Envelope sub{codec,e.n,0,Tape(e.body.n-r.p)};
    r.emit(sub.body,e.body.n-r.p);
    return mergeVotes(unweave(sub),law,mode,count);
}
} // namespace g4
