#pragma once
#include "fields.hpp"
namespace g4 {
// Each state points at a different bit of the shared dictionary. One new
// target bit may come from a copy, a deletion followed by a copy, a
// substitution or a literal insertion. Sum the evidence of all paths.
// The reader updates the same states from already recovered target bits.
struct CloudRule {
    u32 skip,insert,flip;
};
constexpr CloudRule clouds[]={{2,1,1},{4,2,1},{8,4,1},{12,6,1},{16,8,1},
                              {24,12,2},{24,12,8},{16,8,12},{8,4,16},
                              {1,1,16},{1,1,42},{32,16,24},{16,4,2},{4,8,2}};
struct Arc {
    u32 q,start,size,id;
    bool valid(u32 n) const {
        return q<start && start>=16 && start<=n && size && size<=n-start && id<std::size(clouds);
    }
};
template<u32 width> struct Cloud {
    static_assert(width>=4 && width<=16);
    u32 begin, mass[width+2]{};
    CloudRule rule;
    explicit Cloud(Arc a):begin(std::clamp(a.q,width/2,a.start-width/2)-width/2),rule(clouds[a.id]) {
        mass[1+a.q-begin]=32768;
    }
    template<bool encode,class IO,class X> void run(IO &io,X &x,Arc arc) {
        const auto [skip,insert,flip]=rule;
        const u32 equal=256-skip-2*insert-2*flip;
        for(u32 pos=arc.start;pos<arc.start+arc.size;++pos) {
            const u32 word=u32(x.at(begin));
            u32 zero=0,total=0;
            u32 sure[width],both[width];
            for(u32 i=0;i<width;++i) {
                const u32 fixed=mass[i+1]*equal+mass[i]*skip;
                const u32 either=mass[i+1]*flip+mass[i+2]*insert;
                zero+=either+((word>>i&1)?0:fixed);
                total+=fixed+2*either;
                sure[i]=fixed;both[i]=either;
            }
            require(total>0);
            const auto p=std::clamp(u32((u64(zero)*scale+total/2)/total),1u,scale-1);
            u32 bit;
            if constexpr(encode) {
                bit=u32(x.w[pos>>6]>>(pos&63))&1;
                io.events.push_back(u16(p+(bit<<probBits)));
            } else {
                bit=io.ans.pop(p,io.r);
                x.put(bit,1);
            }
            u32 low=0,high=0,big=0;
            for(u32 i=0;i<width;++i) {
                const u32 v=both[i]+(((word>>i&1)==bit)?sure[i]:0);
                if(i<width/2-1) low+=v;
                if(i>width/2) high+=v;
                mass[i+1]=v;big=std::max(big,v);
            }
            const u32 selected=bit?total-zero:zero;
            const int move=high>selected/2?1:low>selected/2?-1:0;
            const u32 shift=std::max(16u,u32(std::bit_width(big)))-16;
            if(move<0) {
                for(u32 i=width;i>0;--i) mass[i]=mass[i-1]>>shift;
            } else {
                for(u32 i=1;i<=width;++i) mass[i]=mass[i+move]>>shift;
            }
            begin+=u32(1+move);
            if(begin+width>pos+1) --begin;
        }
    }
};
template<u32 width> Tape arcCode(const Tape &x,Arc a) {
    require(a.valid(x.n));
    Tape b(x.n);b.put(a.q,19);b.put(a.start,19);b.put(a.size-1,19);b.put(a.id,4);
    b.append(x,0,a.start);b.append(x,a.start+a.size,x.n-a.start-a.size);
    Decisions io;io.events.reserve(a.size);
    Cloud<width>(a).template run<true>(io,x,a);io.finish(b);return b;
}
template<u32 width> Tape undoArc(const Envelope &e) {
    Reader r{e.body};
    const Arc a{r.get(19),r.get(19),1+r.get(19),r.get(4)};
    require(a.valid(e.n));
    Tape x(e.n);
    r.emit(x,a.start);
    const u32 tail=e.n-a.start-a.size;
    const auto past=r.p;require(tail<=e.body.n-r.p);r.p+=tail;
    Restore io(r);
    Cloud<width>(a).template run<false>(io,x,a);
    io.ans.finish(r);
    x.append(e.body,past,tail);return x;
}
}
