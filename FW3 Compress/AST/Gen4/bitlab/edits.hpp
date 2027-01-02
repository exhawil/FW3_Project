#pragma once
#include "bits.hpp"
#if defined(__AVX2__) && !defined(__CUDACC__)
#include <immintrin.h>
#define G4_VECTOR 1
#endif

namespace g4 {
// Put a dictionary phrase and a target phrase onto one path. At a mismatch
// the first target bit is the complement of the reference, so it is free.
// a bits belong only to the dictionary; b bits belong only to the target.
// Both can be nonzero, and the sign can change repeatedly within one phrase.
struct Step {
    u32 a=0,b=0,same=0;
    bool operator==(const Step&) const=default;
    u32 span() const {return b+same;}
    u32 literals() const {return b?b-1:0;}
    bool legal() const {return (a || b) && a<=63 && b<=63 && span()!=0;}
};
struct Answers {
    Step items[8]{};
#if defined(G4_VECTOR)
    u32 keys[8]{};
    static u32 id(Step s) {return (s.same<<12)|(s.a<<6)|s.b;}
#endif
    u32 size=0;
    u32 index(Step s) const {
#if defined(G4_VECTOR)
        __m256i match=_mm256_cmpeq_epi32(_mm256_set1_epi32(int(id(s))),
                      _mm256_loadu_si256(reinterpret_cast<const __m256i*>(keys)));
        const auto i=std::countr_zero(256u|u32(_mm256_movemask_ps(_mm256_castsi256_ps(match))));
        return u32(i)<size?u32(i):8u;
#else
        for(u32 i=0;i<size;++i) if(items[i]==s) return i;
        return 8;
#endif
    }
    void learn(Step s) {
        u32 i=index(s);
        if(i==8) {i=std::min(size,7u);size=std::min(8u,size+1);}
        for(;i;i--) {
            items[i]=items[i-1];
#if defined(G4_VECTOR)
            keys[i]=keys[i-1];
#endif
        }
        items[0]=s;
#if defined(G4_VECTOR)
        keys[0]=id(s);
#endif
    }
};
enum EditSet : u32 {
    MatchOnly, AddOnly, CutOnly, ChangeOnly, Joint, Memo, AddReuse, CutReuse, ChangeReuse,
    Monotone, MonoReuse, Separate, SeparateReuse, Sets
};
inline bool useBook(EditSet m) {
    return m==Memo || m==AddReuse || m==CutReuse || m==ChangeReuse || m==MonoReuse || m==SeparateReuse;
}
inline EditSet searchSet(EditSet m) {
    switch(m) {
    case AddReuse:return AddOnly;
    case CutReuse:return CutOnly;
    case ChangeReuse:return ChangeOnly;
    case Memo:return Joint;
    case MonoReuse:return Monotone;
    case SeparateReuse:return Separate;
    default:return m;
    }
}
struct Evidence {
    u32 phrases=0,steps=0,mixed=0,reverse=0,forward=0,unequal=0,dual=0,reused=0;
    u32 plus=0,minus=0,both=0,literal=0,shared=0;
    u64 answers=0;
    void tally(Step s) {
        ++steps;
        if(!s.a) ++minus;
        else if(!s.b) ++plus;
        else {++both;unequal+=s.a!=s.b;}
        shared+=s.same;literal+=s.literals();
    }
};
inline u32 shapeCost(Step s) {
    if(s.a<=1 && s.b<=1) return 2;
    return 4+(s.a?gammaBits(s.a):0)+(s.b && s.b!=s.a?gammaBits(s.b):0);
}
inline void writeShape(Tape &dst,Step s) {
    if(s.a<=1 && s.b<=1) dst.put(s.a?(s.b?2:0):1,2);
    else {
        dst.put(3,2);
        dst.put(!s.b?0:!s.a?1:s.a==s.b?2:3,2);
        if(s.a) dst.gamma(s.a);
        if(s.b && s.b!=s.a) dst.gamma(s.b);
    }
    dst.gamma(s.same+1);
}
inline Step readShape(Reader &r) {
    Step s;
    switch(r.get(2)) {
    case 0:s.a=1;break;
    case 1:s.b=1;break;
    case 2:s.a=s.b=1;break;
    default:
        switch(r.get(2)) {
        case 0:s.a=r.gamma();break;
        case 1:s.b=r.gamma();break;
        case 2:s.a=s.b=r.gamma();break;
        case 3:s.a=r.gamma();s.b=r.gamma();break;
        }
        require(s.a>1 || s.b>1);
        break;
    }
    s.same=r.gamma()-1;
    require(s.legal());
    return s;
}
inline u32 answerCost(Step s,const Answers &book,bool memo) {
    const bool seen=memo && book.index(s)<8;
    return 1+u32(memo)+s.literals()+(seen?3:shapeCost(s)+gammaBits(s.same+1));
}
inline void writeStep(Tape &dst,const Tape &x,u32 p,Step s,Answers &book,bool memo,Evidence &stats) {
    const u32 before=dst.n;
    dst.put(1,1);
    const u32 code=memo?book.index(s):8;
    if(memo) dst.put(code!=8,1);
    if(code!=8) {dst.put(code,3);++stats.reused;}
    else writeShape(dst,s);
    if(s.b>1) dst.append(x,p+1,s.b-1);
    require(dst.n-before==answerCost(s,book,memo));
    if(memo) book.learn(s);
    stats.answers+=dst.n-before;
    stats.tally(s);
}
inline Step readStep(Reader &r,Answers &book,bool memo) {
    Step s;
    if(memo && r.get(1)) {
        const u32 idx=r.get(3);
        require(idx<book.size);
        s=book.items[idx];
    } else s=readShape(r);
    if(memo) book.learn(s);
    return s;
}
} // namespace g4
