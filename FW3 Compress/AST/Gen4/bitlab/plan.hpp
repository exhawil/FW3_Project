#pragma once
#include "path.hpp"
#include "scout.hpp"
namespace g4 {
struct Phrase {u32 literal,distance,length,stop;};
struct Plan {
    std::vector<Phrase> phrases;
    std::vector<Step> steps;
    void clear() {phrases.clear();steps.clear();}
};
struct Charges {
    u64 lit=0,edits=0,ref=0,run=0,decision=0,answer=0,entries=0,steps=0;
    u64 total() const {return lit+edits+ref+run+decision+answer;}
};
template<class Action> inline void findPhrases(const Tape &x,const Hits &ix,Action emit) {
    u32 end=0;
    for(u32 d=1;d<=64 && d+32<=x.n;++d) {
        if((u32(x.at(0))^u32(x.at(d)))==0) {
            const u32 n=prefix(x,0,d,x.n-d);
            if(n>=48) {end=emit(Match{d,d,n});break;}
        }
    }
    for(u32 j=end>>5;j<(x.n+31)/32;j=std::max(j+1,end>>5)) {
        if(!ix.v[j]) continue;
        const u32 p=hitPos(j,ix.v[j]),src=hitSrc(ix.v[j]);
        if(p<end) continue;
        require(src<p && p<x.n);
        const u32 back=suffix(x,src,p,std::min(src,p-end));
        const u32 start=p-back,length=back+prefix(x,p,src,x.n-p);
        if(length<12) continue;
        end=emit(Match{start,p-src,length});
    }
}
template<class I> inline void makePlan(const Tape &x,const I &ix,Plan &out,bool memo=true,EditSet policy=Joint) {
    out.clear();
    u32 end=0;
    Answers book;
    findPhrases(x,ix,[&](Match m) {
        u32 p=m.p+m.n,d=m.d;
        if(m.n<32) {
            const int expected=24+int(std::bit_width(m.p-1))/4;
            const auto next=Parse{x,book,policy,p,d,memo,0}.search();
            if(int(m.n)+next.gain<expected) return end;
        }
        int sign=0;
        auto append=[&](Step s) {
            if(policy==Monotone && s.a!=s.b) sign=s.a>s.b?1:-1;
            if(memo) book.learn(s);
            out.steps.push_back(s);
            d+=s.b;d-=s.a;
            p+=s.span();
        };
        while(p<x.n) {
            auto q=Parse{x,book,policy,p,d,memo,sign}.search();
            if(q.gain<=0) break;
            append(q.first);
            if(q.second.legal()) append(q.second);
        }
        out.phrases.push_back({m.p-end,m.d,m.n,u32(out.steps.size())});
        return end=p;
    });
    if(end<x.n) out.phrases.push_back({x.n-end,0,0,u32(out.steps.size())});
}
inline void price(const Plan &p,Charges &c) {
    Answers book;
    u32 pos=0;
    for(u32 i=0,j=0;i<p.phrases.size();++i) {
        const Phrase &m=p.phrases[i];
        c.lit+=m.literal;
        c.run+=gammaBits(1+m.literal);
        if(!m.distance) break;
        pos+=m.literal;
        c.ref+=std::bit_width(pos-1);
        pos+=m.length;++c.entries;
        c.run+=gammaBits(m.length-15);
        c.decision+=i+1<p.phrases.size();
        for(;j<m.stop;++j) {
            const Step s=p.steps[j];
            c.edits+=s.literals();
            c.answer+=answerCost(s,book,true)-s.literals();
            ++c.steps;pos+=s.span();book.learn(s);
        }
    }
}
} // namespace g4
