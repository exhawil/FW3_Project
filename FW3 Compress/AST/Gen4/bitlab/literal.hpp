#pragma once
#include "fields.hpp"
namespace g4 {
// Each unmatched bit gets a virtual prefix from two independent sources.
// The reference after the gap is read before the gap, never the future data.
struct Law {u32 nearBits,left,right;};
constexpr Law laws[]={
    {0,0,0},{4,0,0},{7,0,0},{9,0,0},{11,0,0},{13,0,0},
    {5,1,1},{7,1,1},{9,1,1},{5,2,2},{7,2,2},{7,3,3},
    {7,0,3},{7,3,0},{9,0,3},{9,3,0}
};
struct VirtualPrefix {
    Law rule;
    std::array<Counter,8192> dict{};
    u32 prevDistance=0;
    explicit VirtualPrefix(u32 id):rule(laws[id]){}
    static u32 previous(const Tape &x,u32 p,u32 length) {
        if(!length) return 0;
        return p>=length?u32(x.at(p-length))&u32(lo(length)):u32(x.w[0]&lo(p))<<(length-p);
    }
    static u32 other(const Tape &x,u32 p,u32 d,u32 len) {
        return !len || !d || d>p?0:previous(x,p+1-d,len);
    }
    u32 key(const Tape &x,u32 p,u32 next) const {
        u32 v=previous(x,p,rule.nearBits);
        v=(v<<rule.left)|other(x,p,prevDistance,rule.left);
        return (v<<rule.right)|other(x,p,next,rule.right);
    }
    void send(Decisions &io,const Tape &x,u32 p,u32 size,u32 next) {
#if defined(G4_PREFIX_FAST)
        if(!rule.left && !rule.right && size>=16) {
            const u32 width=rule.nearBits;
            const u32 mask=(1u<<width)-1;
            const size_t at=io.events.size();
            io.events.resize(at+size);
            auto *events=io.events.data()+at;
            for(u32 j=0;j<size;j+=32) {
                const u32 count=std::min(size-j,32u);
                u64 combined=(x.at(p+j)<<width)|previous(x,p+j,width);
                for(u32 i=0;i<count;++i) {
                    const u32 value=u32(combined),bit=(value>>width)&1;
                    auto &a=dict[value&mask];
                    events[j+i]=u16(a.freq()+(bit<<probBits));
                    a.add(bit);combined>>=1;
                }
            }
            return;
        }
#endif
        for(u32 end=p+size;p<end;++p) {
            const u32 b=u32(x.w[p>>6]>>(p&63))&1;
            auto &a=dict[key(x,p,next)];
            io.events.push_back(u16(a.freq()+(b<<probBits)));
            a.add(b);
        }
    }
    void receive(Restore &io,Tape &x,u32 size,u32 next) {
#if defined(G4_PREFIX_FAST)
        if(!rule.left && !rule.right && size>=16) {
            const auto width=rule.nearBits;
            u32 state=previous(x,x.n,width);
            for(u32 j=0;j<size;j+=32) {
                const auto n=std::min(size-j,32u);
                u32 value=0;
                for(u32 i=0;i<n;++i) {
                    auto &a=dict[state];
                    const auto bit=io.ans.pop(a.freq(),io.r);
                    a.add(bit);value|=bit<<i;
                    state=(state>>1)|(bit<<(width-1));
                }
                x.put(value,n);
            }
            return;
        }
#endif
        for(u32 i=0;i<size;++i) {
            auto &a=dict[key(x,x.n,next)];
            const u32 b=io.ans.pop(a.freq(),io.r);
            a.add(b);x.put(b,1);
        }
    }
};
} // namespace g4
