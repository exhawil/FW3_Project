#pragma once
#include "blend.hpp"
namespace g4 {
struct Mass {
    u32 log,delay,context;
    bool valid() const {return log>=3 && log<=9 && delay<32 && context<4;}
};
template<class IO> inline u32 getMass(IO &io,u32 log,u32 previous,u32 count=0) {
    u32 state=1;
    const u32 base=(previous&7)*1024;
    for(u32 i=log+1;i--;) state=state*2+io.bit(base+state,(count>>i)&1);
    return state-(2u<<log);
}
template<bool encode,class IO,class X>
inline u32 countPath(IO &io,X &x,u32 n,Mass m) {
    u32 group=1u<<m.log,prev=4,history=0,deleted=0;
    std::array<Vote,64> small{};
    std::vector<Vote> large(1u<<13);
    Vote global;
    for(u32 start=0;start<n;start+=group) {
        const auto length=std::min(n-start,group);
        u32 ones=0;
        if constexpr(encode) {
            for(u32 k=0;k<length;k+=64)
                ones+=std::popcount(x.at(start+k)&lo(std::min(64u,length-k)));
        }
        ones=getMass(io,m.log,prev,ones);
        require(ones<=length);
        const int balance=int(2*ones)-int(length);
        prev=u32(std::clamp(4+balance/(1<<(m.log/2)),0,7));
        for(u32 k=0;k<length;++k) {
            const u32 left=length-k;
            auto &s=small[history&63];
            auto &l=large[history&8191];
            u32 bit;
            if(ones==0 || ones==left) {
                bit=ones!=0;
                ++deleted;
                if constexpr(encode) require(bit==(x.at(start+k)&1));
            } else {
                const u32 q=quotient((left-ones)*scale+(left>>1),left);
                u32 p=q;
                if(m.context) {
                    const auto center=global.adjust(scale/2,128);
                    const u32 guess=l.adjust(s.adjust(scale/2,32),32);
                    const int weight=m.context==1?0:m.context==2?1:2;
                    const int corrected=int(guess)+weight*(int(q)-int(center))/2;
                    p=u32(std::clamp(corrected,1,int(scale)-1));
                }
                if constexpr(encode) {
                    bit=u32(x.at(start+k))&1;
                    io.events.push_back(u16(p+(bit<<probBits)));
                } else bit=io.ans.pop(p,io.r);
            }
            if constexpr(!encode) x.put(bit,1);
            ones-=bit;
            if(m.context) {
                s.add(bit);l.add(bit);global.add(bit);
                history=history*2+bit;
            }
        }
        require(!ones);
    }
    return deleted;
}
inline Tape population(const Tape &x,Mass m,u32 &removed) {
    require(m.valid());
    Tape z(x.n);
    if(m.delay) {
        z.append(x,0,std::min(x.n,m.delay));
        for(u32 p=m.delay;p<x.n;p+=64) z.put(x.at(p)^x.at(p-m.delay),std::min(x.n-p,64u));
    }
    Tape out(x.n);
    out.put(m.log-3,3);out.put(m.delay,5);out.put(m.context,2);
    Decisions io;io.events.reserve(x.n+3*(x.n>>m.log));
    removed=countPath<true>(io,m.delay?z:x,x.n,m);
    io.finish(out);return out;
}
inline Tape undoPopulation(const Envelope &e) {
    Reader r{e.body};
    const Mass m{r.get(3)+3,r.get(5),r.get(2)};
    require(m.valid());
    Restore io(r);
    Tape x(e.n);
    countPath<false>(io,x,e.n,m);
    io.ans.finish(r);
    if(m.delay) {
        Tape z(e.n);
        z.append(x,0,std::min(x.n,m.delay));
        for(u32 p=m.delay;p<x.n;p+=m.delay) z.put(x.at(p)^z.at(p-m.delay),std::min(x.n-p,m.delay));
        return z;
    }
    return x;
}
}
