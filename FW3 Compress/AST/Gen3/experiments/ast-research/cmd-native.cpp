// The command writer consumes the in-memory match store once forward
// for rank selection, then reads lengths in reverse to emit ANS bits.
// All working storage is local to a synchronous worker.
#ifdef ROUTE_METER
#include "route-meter.hpp"
#ifdef SCOUT_COUNT
extern "C" __declspec(dllexport) void takeScout(uint64_t* dst){
#else
extern "C" __declspec(dllexport) void takeRoute(uint64_t* dst){
#endif
    for(unsigned j=0;j<12;++j){dst[j]=routeMeter::cells[j];routeMeter::cells[j]=0;}
#ifdef SCOUT_COUNT
    for(unsigned j=0;j<20;++j){dst[12+j]=routeMeter::counts[j];routeMeter::counts[j]=0;}
#endif
}
#endif
#ifdef CMD_METER
#include <chrono>
namespace cmdmeter {
using W=unsigned long long;
static thread_local W stats[16]{};
static W now(){return std::chrono::duration_cast<std::chrono::nanoseconds>(
    std::chrono::steady_clock::now().time_since_epoch()).count();}
static void mark(unsigned i,W& stamp){
    auto t=now();stats[i]+=t-stamp;stamp=t;
}
extern "C" __declspec(dllexport) void commandMeter(W* out){
    for(int i=0;i<16;++i){out[i]=stats[i];stats[i]=0;}
}
}
#define CMD_START auto stamp=cmdmeter::now()
#define CMD_MARK(i) cmdmeter::mark(i,stamp)
#else
#define CMD_START
#define CMD_MARK(i)
#endif
#include "cmd-window.hpp"
#ifdef CMD_PULSE
#include "cmd-pulse.hpp"
#endif
#if defined(CMD_CAPTURE) || defined(CMD_EXEC)
#include "run-copy.hpp"
#ifdef CMD_SPAN
#include "range-rank.hpp"
#endif
#endif
#include <new>
#ifdef LINK_SLOT
#include "link-slot.hpp"
#include <memory>
#endif
namespace streamlab {
#ifdef CMD_CAPTURE
using Capture=bool(*)(B*,size_t,size_t,const B*,size_t,const Cmd*,U);
static thread_local Capture capture;
extern "C" __declspec(dllexport) void setCapture(Capture f){capture=f;}
#endif
using Engine=Weave<2,false>;
struct Sequences{
    const SeqStore_t* store;
    U rep[3];
    Cmd lengths(U j)const{
        auto len=ZSTD_getSequenceLength(store,store->sequencesStart+j);
        return {len.litLength,len.matchLength,0};
    }
    Cmd operator[](U j){
        Cmd v=lengths(j);
        ZSTD_updateRep(rep,store->sequencesStart[j].offBase,v.literal==0);
        v.distance=rep[0];
        return v;
    }
};
#ifdef JOIN_DIRECT
// The private parser retained the actual match distance. No stock
// repeat-state reconstruction is needed to rank this block.
extern "C" bool consumeDirect(const SeqStore_t*);
struct Explicit:Sequences{
    Cmd operator[](U j)const{
        Cmd v=lengths(j);
        v.distance=store->sequencesStart[j].offBase-3;
        return v;
    }
};
#endif
struct Pack{Engine model;Entry entries[maxCmd];B buf[maxWire];};
#ifdef CMD_PULSE
struct Open{Pulse model;Cmd cmds[maxCmd];};
#else
struct Open{Windows model;Cmd cmds[maxCmd];};
#endif
#ifdef CMD_SHARED
// Compaction follows the final command write. The decoder, however,
// still consumes its expanded literals while executing commands.
#ifdef WIDE_PHRASE
constexpr size_t prefix=(wide::phraseSpace+63)&~size_t(63);
#else
constexpr size_t prefix=(2*wide::limit+64+63)&~size_t(63);
#endif
static_assert(alignof(wide::Encoder)<=64 && alignof(Open)<=64 && alignof(Pack)<=64);
#ifdef WIDE_COMPACT
// The phrase lookup lives only during literal compaction, after Pack.
static_assert(sizeof(Pack)>=sizeof(wide::Encoder)+65536*sizeof(uint16_t));
#endif
alignas(64) static thread_local B scratch[std::max({sizeof(Pack),prefix+sizeof(Open),sizeof(wide::Encoder)})];
extern "C" B* commandWorkspace(){return scratch;}
#else
constexpr size_t prefix=0;
alignas(64) static thread_local B scratch[std::max(sizeof(Pack),sizeof(Open))];
#endif
#ifdef LINK_SLOT
#include "link-writer.inc"
#endif
extern "C" size_t commandWrite(B* dst,size_t cap,const SeqStore_t* store,const U* rep){
#ifdef ROUTE_METER
    routeMeter::Watch watch{1};
    ++routeMeter::cells[7];
#endif
#ifdef LINK_SLOT
    if(tapeSource){
        if(tapeSource!=store || !consumeDirect(store))return size_t(-1);
        tapeSource=nullptr;
        return finishTape(dst,cap);
    }
#endif
    auto n=store->sequences-store->sequencesStart;
    if(n<0 || n>maxCmd || cap<2)return size_t(-1);
    auto& w=*::new(static_cast<void*>(scratch)) Pack;
    Sequences seq{store,{rep[0],rep[1],rep[2]}};
    // Fast path leaves room for the theoretical maximum and the final
    // speculative stack store, independent of entropy or alphabet.
    B* buf=cap>=12*size_t(n)+2048?dst:w.buf;
#ifdef CMD_METER
    ++cmdmeter::stats[9];cmdmeter::stats[10]+=n;cmdmeter::stats[11]+=buf!=dst;
#endif
#if defined(CMD_STAGE)
    U z=consumeDirect(store)?w.model.write<0,CMD_STAGE>(buf,w.entries,Explicit{seq},U(n)):
                             w.model.write<0,CMD_STAGE>(buf,w.entries,seq,U(n));
#elif defined(JOIN_DIRECT)
    U z=consumeDirect(store)?w.model.write(buf,w.entries,Explicit{seq},U(n)):
                             w.model.write(buf,w.entries,seq,U(n));
#elif defined(CMD_ECHO_GATE)
    static_assert(CMD_EXEC==22 && CMD_ECHO==1605);
    U z=w.model.selected(buf,w.entries,seq,U(n));
#elif defined(CMD_ECHO)
    static_assert(CMD_EXEC==22 && CMD_ECHO==1605);
    U z=w.model.write<CMD_ECHO>(buf,w.entries,seq,U(n));
#else
    U z=w.model.write(buf,w.entries,seq,U(n));
#endif
    if(z>cap)return size_t(-1);
    if(buf!=dst)std::memcpy(dst,buf,z);
    return z;
}
#ifdef READER_MIX
static thread_local unsigned readerPolicy;
extern "C" __declspec(dllexport) void selectReader(unsigned id){readerPolicy=id;}
#endif
#if defined(READER_MIX) || defined(READER_FIXED)
template<U id>__declspec(noinline) static U readOnly(Open& w,const B* p,U n){
    return w.model.read<3694724u|(id<<25)>(p,n,[&](U i,U l,U m,U r){w.cmds[i]={l,m,r};});
}
#endif
static thread_local bool grouped;
extern "C" bool commandGrouping(bool enabled){
    bool old=grouped;grouped=enabled;return old;
}
struct Carry{
    spanrun::Recent<3> history;
    B* dst;size_t cap,prior;const B* lit;size_t len;Cmd* cmds;
    size_t pos=0,read=0;
    void put(U i,U l,U m,U r){cmds[i]={l,m,r};}
    template<U width>__declspec(noinline) bool flush(U count){
        size_t x=pos,y=read;
        auto win=history;
        for(auto p=cmds;p!=cmds+count;++p){
            auto [l,m,r]=*p;
            U d=win.next(r);
            auto out=dst+x;
            size_t at=x+l,after=at+m;
            if(d-1>=prior+at)return false;
            if((after+width-1<=cap)&(y+l+32<=len)&(d>=m)){
                std::memcpy(out,lit+y,32);
                for(U j=32;j<l;j+=32)std::memcpy(out+j,lit+y+j,32);
                auto q=out+l;
                for(U j=0;j<width;j+=32)std::memmove(q+j,q+j-d,32);
                for(U j=width;j<m;j+=32)std::memcpy(q+j,q+j-d,32);
            }else{
                if(y+l>len || after>cap)return false;
                if(l)std::memcpy(out,lit+y,l);
                runner::scatter(out+l,d,m);
            }
            x=after;y+=l;
        }
        pos=x;read=y;history=win;
        return true;
    }
};
struct Emitter{
    Carry& ctx;U batch;bool large;
    void operator()(U i,U l,U m,U r){ctx.put(i,l,m,r);}
    bool drain(U n){return large?ctx.flush<64>(n):ctx.flush<32>(n);}
};
static size_t streamRead(Open& w,B* dst,size_t cap,size_t prior,const B* src,U n,const B* lit,size_t len,U batch){
    if(len>cap||n<2)return runner::bad;
    Carry ctx{{},dst,cap,prior,lit,len,w.cmds};
    U expected=src[0]+256*src[1];
    U count=w.model.read<CMD_PULSE>(src,n,Emitter{ctx,batch,(cap-len)>W(expected)*21});
    if(count>maxCmd || count!=expected || ctx.pos+len-ctx.read>cap)return runner::bad;
    if(ctx.read<len)std::memcpy(dst+ctx.pos,lit+ctx.read,len-ctx.read);
    return ctx.pos+len-ctx.read;
}
extern "C" size_t commandRead(B* dst,size_t cap,size_t prior,const B* src,size_t size,
                              const B* lit,size_t len)try{
    if(size>maxWire || len>131072 || prior>4194304 || !dst || !lit)return size_t(-1);
    auto& w=*::new(static_cast<void*>(scratch+prefix)) Open;
    if(grouped)return streamRead(w,dst,cap,prior,src,U(size),lit,len,32);
    CMD_START;
    auto save=[&](U i,U l,U m,U d){w.cmds[i]={l,m,d};};
#ifdef CMD_ECHO_GATE
    bool predicted=hasEcho(src,size);
    U count=predicted?w.model.read<2,false,2,CMD_ECHO,true>(src,U(size),save):
                      w.model.read<2,false,2>(src,U(size),save);
#elif defined(CMD_ECHO)
    U count=w.model.read<2,false,2,CMD_ECHO>(src,U(size),save);
#elif defined(READER_MIX)
    U count=readerPolicy==1?readOnly<1>(w,src,U(size)):readerPolicy==3?readOnly<3>(w,src,U(size)):
        readerPolicy==2?readOnly<2>(w,src,U(size)):readOnly<0>(w,src,U(size));
#elif defined(READER_FIXED)
    static_assert(CMD_PULSE==(3694724u|(READER_FIXED<<25)));
    U count=readOnly<READER_FIXED>(w,src,U(size));
#elif defined(CMD_PULSE)
    U count=w.model.read<CMD_PULSE>(src,U(size),save);
#else
    U count=w.model.read<2,false,2>(src,U(size),save);
#endif
    CMD_MARK(4);
    if(count>maxCmd)return size_t(-1);
#ifdef CMD_CAPTURE
    if(capture && !capture(dst,cap,prior,lit,len,w.cmds,count))return size_t(-1);
#endif
#ifdef CMD_EXEC
#ifdef CMD_ECHO_GATE
    if(!predicted)return runner::linear<22,true>(dst,cap,prior,lit,len,w.cmds,count);
#endif
#ifdef CMD_SPAN
    static_assert(!(CMD_SPAN&64));
    const auto produced=spanrun::Fast<CMD_SPAN>{}.finish(dst,cap,prior,lit,len,w.cmds,count);
#else
    const auto produced=runner::execute<CMD_EXEC>(dst,cap,prior,lit,len,w.cmds,count);
#endif
    CMD_MARK(6);
#ifdef CMD_METER
    ++cmdmeter::stats[12];cmdmeter::stats[13]+=count;
#endif
    return produced;
#endif
    History history;
    for(U i=0;i<count;++i){
        U r=w.cmds[i].distance;
        U d=history.resolve(r);w.cmds[i].distance=d;
        if(r>2)history.c=history.b;
        if(r>1)history.b=history.a;
        history.a=d;
    }
    CMD_MARK(5);
    size_t pos=0;
    for(U i=0;i<count;++i){
        auto [l,m,d]=w.cmds[i];
        if(l>len || d>prior+pos+l || !d)return size_t(-1);
        if(l<=16 && m<=16 && d>=m && len>=16 && cap-pos>=32){
            std::memcpy(dst+pos,lit,16);pos+=l;lit+=l;len-=l;
            std::memmove(dst+pos,dst+pos-d,16);pos+=m;continue;
        }
        if(l+m>cap-pos)return size_t(-1);
        if(l)std::memcpy(dst+pos,lit,l);
        pos+=l;lit+=l;len-=l;
        if(m<=d){std::memcpy(dst+pos,dst+pos-d,m);pos+=m;}
        else if(d==1){std::memset(dst+pos,dst[pos-1],m);pos+=m;}
        else while(m){
            U z=std::min(d,m);std::memcpy(dst+pos,dst+pos-d,z);
            pos+=z;m-=z;d*=2;
        }
    }
    if(len>cap-pos)return size_t(-1);
    if(len)std::memcpy(dst+pos,lit,len);
    CMD_MARK(6);
#ifdef CMD_METER
    ++cmdmeter::stats[12];cmdmeter::stats[13]+=count;
#endif
    return pos+len;
}catch(...){return size_t(-1);}
}
