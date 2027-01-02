#pragma once
#include "edits.hpp"
#include "finder.hpp"

namespace g4 {
struct Decision {
    Step first,second;
    int gain=0;
};
struct Parse {
    const Tape &x;
    const Answers &book;
    EditSet mode;
    u32 p,d;
    bool memo;
    int sign;
    Decision best{};

    void consider(Step a,Step b={}) {
        if(!a.legal()) return;
        const u32 bound=a.same+u32(a.b!=0)+b.same+u32(b.b!=0);
        if(bound<=u32(best.gain)+(4+u32(memo))*(1+u32(b.legal()))) return;
        if(mode==Monotone) {
            auto dir=[](Step s) {return int(s.a>s.b)-int(s.a<s.b);};
            const int xdir=dir(a),ydir=dir(b);
            if(xdir*sign<0 || ydir*sign<0 || xdir*ydir<0) return;
        }
        if(mode==Separate && ((a.a && a.b && a.a!=a.b) || (b.a && b.b && b.a!=b.b))) return;
        int gain=int(a.span())-int(answerCost(a,book,memo));
        if(b.legal()) {
            const u32 old=memo?book.index(b):8;
            const bool known=memo && (a==b || old<7 || (old==7 && book.index(a)<8));
            const u32 bits=1+u32(memo)+b.literals()+(known?3:shapeCost(b)+gammaBits(b.same+1));
            gain+=int(b.span())-int(bits);
        }
        if(gain>best.gain) best={a,b,gain};
    }
    static bool allowed(EditSet mode,u32 a,u32 b) {
        return (mode==AddOnly?!b:mode==CutOnly?!a:mode==ChangeOnly?a==b:mode>=Joint);
    }
    Step make(u32 pos,u32 dist,u32 a,u32 b) const {
        if(dist+b<=a || pos+b>x.n) return {};
        const u32 match=prefix(x,pos+b,pos-dist+a,x.n-pos-b);
        return {a,b,match};
    }
#if defined(G4_VECTOR)
    void vectors(bool negative) {
        const u32 stream=negative?p:p-d;
        const u64 low=x.at(stream),high=stream+32<x.n?x.at(stream+32):0;
        const u64 fixed=x.at(negative?p-d:p);
        const __m256i lo4=_mm256_set1_epi64x(low),hi4=_mm256_set1_epi64x(high);
        const __m256i inv=_mm256_set1_epi64x(~fixed),wide=_mm256_set1_epi64x(32);
        __m256i shift=negative?_mm256_set_epi64x(28,29,30,31):_mm256_set_epi64x(3,2,1,0);
        for(int group=0;group<8;++group) {
            const auto part=_mm256_or_si256(_mm256_srlv_epi64(lo4,shift),
                             _mm256_sllv_epi64(hi4,_mm256_sub_epi64(wide,shift)));
            const auto eq=_mm256_xor_si256(part,inv);
            const auto pairs=_mm256_and_si256(eq,_mm256_srli_epi64(eq,1));
            const auto quads=_mm256_and_si256(pairs,_mm256_srli_epi64(pairs,2));
            const auto dozen=_mm256_and_si256(quads,_mm256_and_si256(
                            _mm256_srli_epi64(quads,4),_mm256_srli_epi64(quads,8)));
            const auto valid=_mm256_andnot_si256(_mm256_slli_epi64(eq,1),
                           _mm256_and_si256(dozen,_mm256_set1_epi64x(lo(33))));
            shift=_mm256_add_epi64(shift,_mm256_set1_epi64x(negative?-4:4));
            if(_mm256_testz_si256(valid,valid)) continue;
            alignas(32) u64 bits[4];
            _mm256_store_si256(reinterpret_cast<__m256i*>(bits),valid);
            for(int i=0;i<4;++i) {
                const u32 step=negative?31-4*group-i:4*group+i;
                if((negative && !step) || (!negative && step>=d)) continue;
                const u32 a=negative?0:step,b=negative?step:0;
                for(u64 mask=bits[i];mask;mask&=mask-1) {
                    const u32 j=std::countr_zero(mask);
                    if(p+b+j+12>x.n || (!j && a<=1 && b<=1)) continue;
                    consider(make(p,d,a+j,b+j));
                }
            }
        }
    }
#endif
    Decision search() {
        if(mode==MatchOnly || p==x.n) return {};
        // A two-operation path can cross an island too small to be worth
        // copying on its own, even if the net displacement is exactly zero.
        for(u32 k=1;k<=3;++k) {
            const u32 a=k&1,b=k>>1;
            if(!allowed(mode,a,b)) continue;
            const Step first=make(p,d,a,b);
            if(!first.legal()) continue;
            consider(first);
            const u32 end=p+first.span();
            if(end==x.n || first.same>31) continue;
            for(u32 m=1;m<=3;++m) {
                const u32 c=m&1,e=m>>1;
                if(!allowed(mode,c,e)) continue;
                const Step second=make(end,d+b-a,c,e);
                if(second.legal()) consider(first,second);
            }
        }
        if(best.gain>96 || x.n-p<12) return best;
#if defined(G4_VECTOR)
        if(mode>=Joint) {
            vectors(true);vectors(false);return best;
        }
#endif
        // One 64-bit diagonal tests many simultaneous (a,b) pairs. A and B
        // are not required to be equal. Avoid charging payload for already
        // matching tails by accepting only the start of a run.
        const int from=mode==AddOnly || mode==ChangeOnly?0:-31;
        const int to=mode==CutOnly || mode==ChangeOnly?0:std::min(31,int(d)-1);
        for(int shift=from;shift<=to;++shift) {
            const u32 a0=shift>0?u32(shift):0,b0=shift<0?u32(-shift):0;
            if(p+b0+12>x.n) continue;
            const u64 equal=~(x.at(p+b0)^x.at(p-d+a0));
            const u64 pairs=equal&(equal>>1),quads=pairs&(pairs>>2);
            u64 starts=(quads&(quads>>4)&(quads>>8))&~(equal<<1)&lo(33);
            if(mode==AddOnly || mode==CutOnly) starts&=1;
            while(starts) {
                const u32 j=std::countr_zero(starts);
                starts&=starts-1;
                if(p+b0+j+12>x.n || (!j && a0<=1 && b0<=1)) continue;
                consider(make(p,d,a0+j,b0+j));
            }
        }
        return best;
    }
};
struct Match {u32 p,d,n;};
template<class Action> inline void findPhrases(const Tape &x,const Index &ix,Action emit) {
    u32 end=0;
    for(u32 d=1;d<=64 && d+32<=x.n;++d) {
        if((u32(x.at(0))^u32(x.at(d)))==0) {
            const u32 n=prefix(x,0,d,x.n-d);
            if(n>=48) {end=emit(Match{d,d,n});break;}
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
            const u32 start=p-back,n=back+prefix(x,p,src,x.n-p);
            if(n<=std::bit_width(start-1)+gammaBits(n-15)+gammaBits(start-end+1)+1 && n<44) continue;
            end=emit(Match{start,d,n});
            if(end>=(k+1)*64) break;
        }
    }
}
inline Tape pathCode(const Tape &x,const Index &ix,EditSet set,Evidence &stats) {
    Tape out(x.n);
    const bool memo=useBook(set);
    out.put(memo,1);
    u32 end=0;
    Answers book;
    auto literal=[&](u32 p) {
        out.gamma(p-end+1);
        out.append(x,end,p-end);
        stats.literal+=p-end;
    };
    findPhrases(x,ix,[&](Match m) {
        literal(m.p);
        out.put(m.d-1,std::bit_width(m.p-1));out.gamma(m.n-15);
        ++stats.phrases;
        stats.shared+=m.n;
        u32 d=m.d,p=m.p+m.n;
        bool add=false,cut=false,pos=false,neg=false;
        int sign=0;
        auto append=[&](Step s) {
            writeStep(out,x,p,s,book,memo,stats);
            if(s.a>s.b) {stats.reverse+=sign<0;pos=true;sign=1;}
            if(s.b>s.a) {stats.forward+=sign>0;neg=true;sign=-1;}
            add|=s.a!=0;cut|=s.b!=0;
            d+=s.b;d-=s.a;
            p+=s.span();
        };
        while(p<x.n) {
            auto q=Parse{x,book,searchSet(set),p,d,memo,sign}.search();
            if(q.gain<=0) {out.put(0,1);break;}
            append(q.first);
            if(q.second.legal()) append(q.second);
        }
        stats.mixed+=add && cut;
        stats.dual+=pos && neg;
        return end=p;
    });
    if(end<x.n) literal(x.n);
    return out;
}
inline Tape decodePath(const Envelope &e) {
    Reader r{e.body};
    const bool memo=r.get(1)!=0;
    Tape out(e.n);
    Answers book;
    while(out.n<e.n) {
        const u32 literal=r.gamma()-1;
        require(literal<=e.n-out.n);
        r.emit(out,literal);
        if(out.n==e.n) break;
        require(out.n!=0);
        u32 d=1+r.get(std::bit_width(out.n-1));
        const u32 n=15+r.gamma();
        require(n<=e.n-out.n);
        out.copy(d,n);
        while(out.n<e.n && r.get(1)) {
            Step s=readStep(r,book,memo);
            require(s.span()<=e.n-out.n && s.a<d+s.b);
            const u32 source=out.n-d;
            const u32 first=1^u32(out.at(source)&1);
            if(s.b) {
                out.put(first,1);
                if(s.b>1) r.emit(out,s.b-1);
            } else require((out.at(source+s.a)&1)==first);
            d+=s.b;d-=s.a;
            out.copy(d,s.same);
        }
    }
    require(r.p==e.body.n);
    return out;
}
} // namespace g4
