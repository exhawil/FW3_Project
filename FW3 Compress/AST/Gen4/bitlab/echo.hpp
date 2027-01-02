#pragma once
#include "plan.hpp"
#include "blend.hpp"
namespace g4 {
struct Rhythm {
    u32 w=0,phase=0;
    bool valid() const {return w>=2 && w<=16 && phase<w;}
};
inline u32 cadence(const Tape &x,const Hits &h) {
    u32 total=0;
    std::array<u32,17> score{};
    for(u32 j=0;j<(x.n+31)/32;j+=3) {
        const auto v=h.v[j];
        if(!v) continue;
        const u32 d=hitPos(j,v)-hitSrc(v);
        ++total;
        for(u32 k=2;k<=16;++k) score[k]+=d%k==0;
    }
    if(total<12) return 0;
    for(u32 k=16;k>=2;--k) {
        if(score[k]*8>=total*7) return k;
    }
    return 0;
}
// Phase is learned from recurring prefixes, not the storage origin.
inline Rhythm rhythm(const Tape &x,u32 width) {
    require(width>=2 && width<=16 && x.n>=2*width);
    std::array<u16,65536> bins{};
    const u32 n=std::min(2048u,(x.n-width)/width);
    const u32 step=std::max(1u,((x.n-width)/width)/n)*width;
    u32 best=0,first=0;
    for(u32 k=0;k<width;++k) {
        u32 score=0;
        for(u32 i=0;i<n;++i) {
            auto &b=bins[u32(x.at(k+i*step))&u32(lo(width))];
            score+=std::bit_width(u32(++b));
        }
        if(score>best) {best=score;first=k;}
        for(u32 i=0;i<n;++i) bins[u32(x.at(k+i*step))&u32(lo(width))]=0;
    }
    return {width,first};
}
// Every candidate address can be reconstructed at the reader, including
// those skipped after a successful earlier guess. Store only the answers.
struct EchoBook {
    static constexpr u32 cap=1<<15;
    std::vector<u32> rows;
    std::vector<Vote> near,wide;
    std::array<Vote,256> plain{};
    u32 w,mask;
    explicit EchoBook(u32 length):rows(5*cap),near(16384),wide(65536),w(length),mask(u32(lo(length))) {}
    static u32 hash(u64 value) {return u32((value*0x9e3779b97f4a7c15ull)>>(64-15));}
    u32 width(u32 j) const {
        constexpr u32 weights[]={1,2,3,5,8};
        return std::min(64u,w*weights[j]);
    }
    u32 slot(u32 k,u64 context) const {return k*cap+hash(context);}
    void observe(const Tape &x,u32 p,u32 evidence) {
        const u64 past=p>=64?x.at(p-64):0;
        const u32 item=evidence&4?u32(x.at(p))&mask:0;
        for(u32 j=0;j<5;++j) {
            const auto len=width(j);
            if(p<len) break;
            const auto context=p>=64?past>>(64-len):x.at(p-len)&lo(len);
            auto &v=rows[slot(j,context)];
            const u32 q=v&(frameBits-1);
            const bool certain=(evidence&4) && q && item==(w<=12?v>>20:u32(x.at(q))&mask);
            v=p|(u32(certain)<<19)|(item<<20);
        }
    }
    template<bool encode,class C,class X> void literal(C &io,X &x,u32 pos,u32 style,u32 prediction,
                                                       const u32 *avoid,u32 count,u32 evidence) {
        const u32 prev=VirtualPrefix::previous(x,pos,w);
        const u32 bits=std::min(24u,2*w);
        const u32 last=VirtualPrefix::previous(x,pos,bits);
        const u32 z=style&1?prediction:0;
        const u32 s1=(prev*0xa24baed5u)>>18,s2=(last*0x9e3779b1u)>>16;
        u32 node=1,word=0;
        static_assert(sizeof(u32)>=4);
        for(u32 k=0;k<w;++k) {
            const u32 shift=style&2?w-1-k:k;
            auto &c=plain[node&255];
            auto &m=near[(s1^node)&16383];
            auto &l=wide[(s2^node)&65535];
            const u32 f=std::clamp(l.adjust(m.adjust(c.adjust(scale/2,2),5),5),1u,scale-1);
            u32 b=0;
            bool forced=false;
            if((style&16) && k+1==w) {
                const auto other=mask^(1u<<shift);
                for(u32 i=0;i<count;++i) {
                    const auto v=avoid[i]^z;
                    if((v&other)==word) {
                        const u32 pick=1^((v>>shift)&1);
                        require(!forced || b==pick);
                        forced=true;b=pick;
                    }
                }
            }
            if(forced) {
                if constexpr(encode) require(b==((x.at(pos)^z)>>shift&1));
            } else if constexpr(encode) {
                b=u32((x.at(pos)^z)>>shift)&1;
                io.events.push_back(u16(f+(b<<probBits)));
            } else {
                b=io.ans.pop(f,io.r);
            }
            word|=b<<shift;
            if(!forced || !(evidence&8)) {c.add(b);m.add(b);l.add(b);}
            node=2*node+b;
        }
        if constexpr(!encode) x.put(word^z,w);
    }
    template<bool encode,u32 fixed=0,class C,class X> void run(C &io,X &x,u32 pos,u32 stop,u32 rule,u32 motionRule,u32 strategy) {
        const u32 style=fixed?62:rule,motion=fixed?0:motionRule,evidence=fixed?fixed:strategy;
        u32 prior=0,excluded=0,anchor=0,origin=0;
        u32 last=0,before=0;
        std::array<u32,1024> transitions{},starts{};
        std::array<u32,32> shifts{};
        while(pos<stop) {
            const u32 start=pos;
            const u32 since=(pos-anchor)/w;
            const u32 slot1=(last*0x9e3779b1u)>>22;
            const u32 slot2=(VirtualPrefix::previous(x,pos,std::min(24u,w*2))*0x9e3779b1u)>>22;
            const u32 slot3=std::min(31u,since);
            u32 tried[16],avoid[17],n=0,nv=0,prediction=0;
            if((style&4) && prior) avoid[nv++]=excluded;
            auto propose=[&](u32 q,u32 j,u32 trust=0) {
                if(!q || q+w>pos) return false;
                bool seen=false;
                if(!(style&8)) for(u32 i=0;i<n;++i) seen|=tried[i]==q;
                if(seen) return false;
                const u32 guess=u32(x.at(q))&mask;
                if((style&4) && prior && guess==excluded) return false;
                if(style&8) for(u32 i=0;i<nv;++i) seen|=guess==avoid[i];
                if(seen) return false;
                require(n<16 && nv<17);
                tried[n++]=q;avoid[nv++]=guess;
                if(n==1) prediction=guess;
                u32 vote=j<5?5*std::min(3u,n-1)+j+20*prior:
                                60+12*std::min(3u,n-1)+(j-5)+48*prior;
                u32 feature=trust<<2;
                if((evidence&1) && j) {
                    const u32 k=j>=5?2:j-1,need=width(k);
                    if(pos>=need) {
                        const u32 item=rows[slot(k,x.at(pos-need)&lo(need))],v=item&(frameBits-1);
                        const bool stored=(evidence&4) && w<=12;
                        feature|=u32(v!=0 && (stored?(item>>20)==guess:(x.at(v)&mask)==guess));
                    }
                }
                if((evidence&2) && pos-q<128*w) feature|=2;
                vote+=feature*256;
                const u32 match=encode && guess==(x.at(pos)&mask);
                if(!io.bit(4600+vote,match)) return false;
                u32 span=0;
                if constexpr(encode) span=prefix(x,q,pos,stop-pos)/w;
                const auto model=j<5?j+(n>1?5:0):10+(j-5);
                const u32 size=1+number(io,model,span?span-1:0);
                require(size<=(stop-pos)/w);
                if constexpr(!encode) x.copy(pos-q,size*w);
                if(motion) {
                    const u32 d=pos-q;
                    if(last!=d) {
                        if(last) {
                            transitions[slot1]=d;
                            shifts[slot3]=d-last;
                        }
                        before=last;last=d;
                    }
                    starts[slot2]=d;
                }
                pos+=size*w;prior=size>=3?2:1;
                origin=q+size*w;anchor=pos;
                if((style&4) && pos<stop) excluded=u32(x.at(origin))&mask;
                return true;
            };
            // The last verified run leaves two cursors. Advancing one, both,
            // or neither side is an implicit answer with no transmitted address.
            if((style&224) && anchor && pos-anchor<=w*6) {
                const u32 gap=pos-anchor,next=origin+gap;
                if((style&32) && gap) propose(next,5);
                if((style&64) && pos==start) propose(origin,gap?6:7);
                if((style&64) && pos==start) propose(origin+w,8);
                if((style&128) && pos==start) {
                    if(gap) propose(next-w,9);
                    if(pos==start) propose(next+w,10);
                    if(pos==start) propose(next+2*w,11);
                    if(pos==start && gap>=2*w) propose(next-2*w,12);
                }
            }
            auto recall=[&](u32 d,u32 model) {
                if(pos==start && d && pos>d) propose(pos-d,model);
            };
            if(motion && pos==start) {
                if(motion&1) recall(before,13);
                if(motion&2) recall(transitions[slot1],14);
                if(motion&4) recall(starts[slot2],15);
                if((motion&8) && last && shifts[slot3]) recall(last+shifts[slot3],16);
            }
            for(u32 k=5;k && pos==start;) {
                const auto j=--k,len=width(j);
                if(pos<len) continue;
                const u64 context=x.at(pos-len)&lo(len);
                const u32 info=rows[slot(j,context)],q=info&(frameBits-1);
                if(!q || (x.at(q-len)&lo(len))!=context) continue;
                propose(q,j,(info>>19)&1);
            }
            if(pos==start) {
                literal<encode>(io,x,pos,style,prediction,avoid,nv,evidence);
                pos+=w;prior=0;
            }
            for(u32 j=start;j<pos;j+=w) observe(x,j,evidence);
        }
    }
};
inline Tape echo(const Tape &x,Rhythm r,u32 style,u32 motion=0,u32 evidence=0) {
    require(r.valid() && r.phase<=x.n && style<=255);
    Tape out(x.n);
    const u32 tail=(x.n-r.phase)%r.w,stop=x.n-tail;
    out.put(r.w-1,4);out.put(r.phase,4);out.put(style,style<4?2:8);
    require(motion<=15);
    if(motion) out.put(motion,4);
    require(evidence<=15);
    if(evidence) out.put(evidence,4);
    out.append(x,0,r.phase);out.append(x,stop,tail);
    Decisions io;
    io.events.reserve(x.n/3);
    EchoBook book(r.w);
    book.run<true>(io,x,r.phase,stop,style,motion,evidence);
    io.finish(out);
    return out;
}
inline Tape undoEcho(const Envelope &e,bool extended=false,bool movement=false,bool trust=false) {
    Reader r{e.body};
    const Rhythm cycle{1+r.get(4),r.get(4)};
    const u32 style=r.get(extended?8:2);
    const u32 motion=movement?r.get(4):0;
    const u32 evidence=trust?r.get(4):0;
    require(!trust || evidence);
    require(!movement || motion);
    require(!extended || style>=4);
    require(cycle.valid() && cycle.phase<=e.n);
    const u32 tail=(e.n-cycle.phase)%cycle.w,stop=e.n-tail;
    Tape x(e.n);
    r.emit(x,cycle.phase);const auto end=r.get(tail);
    Restore io(r);
    EchoBook book(cycle.w);
    book.run<false>(io,x,cycle.phase,stop,style,motion,evidence);
    io.ans.finish(r);
    x.put(end,tail);
    require(x.n==e.n);
    return x;
}
template<u32 evidence> inline Tape trusted(const Tape &x,Rhythm r) {
    require(r.valid() && r.phase<=x.n);
    Tape out(x.n);
    const u32 tail=(x.n-r.phase)%r.w,stop=x.n-tail;
    out.put(r.w-1,4);out.put(r.phase,4);
    out.append(x,0,r.phase);out.append(x,stop,tail);
    Decisions io;io.events.reserve(x.n/2);
    EchoBook book(r.w);
    book.run<true,evidence>(io,x,r.phase,stop,62,0,evidence);
    io.finish(out);return out;
}
template<u32 evidence> inline Tape undoTrusted(const Envelope &e) {
    Reader r{e.body};
    const Rhythm cycle{1+r.get(4),r.get(4)};
    require(cycle.valid() && cycle.phase<=e.n);
    const u32 tail=(e.n-cycle.phase)%cycle.w,stop=e.n-tail;
    Tape x(e.n);
    r.emit(x,cycle.phase);const auto end=r.get(tail);
    Restore io(r);
    EchoBook book(cycle.w);
    book.run<false,evidence>(io,x,cycle.phase,stop,62,0,evidence);
    io.ans.finish(r);x.put(end,tail);require(x.n==e.n);return x;
}
} // namespace g4
