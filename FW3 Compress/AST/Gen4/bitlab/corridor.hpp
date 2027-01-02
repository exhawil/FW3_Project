#pragma once
#include "cloud.hpp"
#include "cloud_avx.hpp"
#include "drift.hpp"
namespace g4 {
struct Corridor {
    u32 first=0,count=0,strength=0,change=0;
    std::array<u32,tracks> lag{};
};
inline u32 diff(u32 a,u32 b) {return a>b?a-b:b-a;}
inline Corridor corridor(const PathMap &vote,u32 length) {
    Corridor route;
#if !defined(G4_MOVING)
    if(vote.initial.excess<80) return route;
#endif
    const u32 n=(length+1023)/1024;
    require(n<=tracks);
    const auto *v=vote.track;
    int sum=0,best=0;u32 begin=1;
    auto near=[&](u32 a,u32 b) {
        return v[b].strength>=1850 && v[b].lag && diff(v[a].lag,v[b].lag)<64;
    };
    auto usable=[&](u32 k) {
        const auto &m=v[k];
        return m.strength>=1850 && m.lag>=16 && m.lag<=1024*k &&
              ((k>1 && near(k,k-1)) || (k+1<n && near(k,k+1)));
    };
    for(u32 k=1;k<n;++k) {
        sum+=usable(k)?2:-3;
        if(sum<0) {sum=0;begin=k+1;}
        if(sum>best) {best=sum;route.first=begin;route.count=k+1-begin;}
    }
    if(best<12) return {};
    for(u32 i=0;i<route.count;++i) {
        const u32 k=route.first+i;
        const u32 lag=usable(k)?v[k].lag:i?route.lag[i-1]:0;
        require(lag>=16 && lag<=k*1024);
        route.lag[i]=lag;
        if(i) route.change+=std::min(64u,diff(lag,route.lag[i-1]));
        route.strength+=std::min(8200,std::max(0,v[k].strength));
    }
    route.strength/=route.count;route.change=route.change*256/(route.count-1);
    return route;
}
inline u32 zig(u32 old,u32 value) {
    return value>=old?2*(value-old):2*(old-value)-1;
}
inline u32 zag(u32 old,u32 delta) {
    const u32 distance=(delta+1)/2;
    require(!(delta&1) || old>=distance);
    return delta&1?old-distance:old+distance;
}
template<u32 width,bool encode,bool accelerated=true,class IO,class X>
inline void sector(IO &io,X &x,Arc a) {
    Cloud<width> state(a);
    for(u32 k=1;k<=width;++k) state.mass[k]=8192u>>(diff(k,1+a.q-state.begin)/2);
#if defined(G4_AVXCLOUD) && defined(__AVX2__) && !defined(__CUDACC__) && !defined(G4_REFERENCE)
    if constexpr(width==16 && accelerated) track16<encode>(state,io,x,a);
    else
#endif
        state.template run<encode>(io,x,a);
}
template<u32 width,bool encode,bool accelerated=true,class IO,class X>
inline void follow(IO &io,X &x,u32 n,const Corridor &v,u32 id) {
    for(u32 i=0;i<v.count;++i) {
        const auto p=(v.first+i)*1024;
        const Arc a{p-v.lag[i],p,std::min(n-p,1024u),id};
        require(a.valid(n));
        sector<width,encode,accelerated>(io,x,a);
    }
}
template<u32 width,bool accelerated=true> Tape routeCode(const Tape &x,const Corridor &v,u32 id) {
    require(v.count && v.first+v.count<=(x.n+1023)/1024 && id<std::size(clouds));
    Tape b(x.n);
    b.put(v.first,9);b.put(v.count-1,9);b.put(id,4);
    b.put(v.lag[0],19);
    for(u32 k=1;k<v.count;++k) b.gamma(1+zig(v.lag[k-1],v.lag[k]));
    const u32 start=v.first*1024,end=std::min(x.n,start+v.count*1024);
    b.append(x,0,start);b.append(x,end,x.n-end);
    Decisions io;io.events.reserve(end-start);
    follow<width,true,accelerated>(io,x,x.n,v,id);
    io.finish(b);return b;
}
template<u32 width,bool accelerated=true> Tape undoRoute(const Envelope &e) {
    Reader r{e.body};
    Corridor c;
    c.first=r.get(9);c.count=r.get(9)+1;
    const u32 id=r.get(4);
    require(c.first && c.first+c.count<=(e.n+1023)/1024 && id<std::size(clouds));
    for(u32 k=0;k<c.count;++k) {
        c.lag[k]=k?zag(c.lag[k-1],r.gamma()-1):r.get(19);
        require(c.lag[k]>=16 && c.lag[k]<=(c.first+k)*1024);
    }
    Tape out(e.n);r.emit(out,c.first*1024);
    const u32 tail=e.n-std::min(e.n,(c.first+c.count)*1024);
    require(tail<=e.body.n-r.p);
    const auto at=r.p;r.p+=tail;
    Restore io(r);
    follow<width,false,accelerated>(io,out,e.n,c,id);
    io.ans.finish(r);
    out.append(e.body,at,tail);return out;
}
inline u32 learnRoute(const Tape &x,const Corridor &v) {
    // Compare probability laws on the same small set of recovered references.
    // The decoder gets the chosen law in four bits and does no selection.
    require(v.count>0);
    const u32 samples=std::min(12u,v.count);
    u32 best=0;u64 price=UINT64_MAX;
    Decisions io;io.events.reserve(samples*96);
    for(u32 k=0;k<std::size(clouds);++k) {
        io.events.clear();
        for(u32 j=0;j<samples;++j) {
            const u32 i=(2*j+1)*v.count/(2*samples),p=(v.first+i)*1024;
            Arc a{p-v.lag[i],p,std::min(x.n-p,96u),k};
            require(a.valid(x.n));
            sector<16,true>(io,x,a);
        }
        WriterANS coder(u32(io.events.size()));
        for(auto it=io.events.rbegin();it!=io.events.rend();++it)
            coder.push(*it>>probBits,*it&(scale-1));
        const u64 cost=(u64(coder.stack.n)<<32)+coder.x;
        if(cost<price) {price=cost;best=k;}
    }
    return best;
}
}
