#pragma once
// Called inside namespace slots. This study reads the same events as
// the production-sized table and cannot influence any parse decision.
namespace reuseAudit {
struct Row {
    U64 pairs,misses,direct,repeats,gained,lost,usable,bytes,identical;
};
struct Offer{U32 begin,end,dist,hot,writes;};
struct Pending{Row* row;Offer alt;};
struct Entry{U32 pos,stamp,hot;};
struct Tables{
    Row rows[32][4][5]{};
    std::vector<Entry> current,wide,large,second,protectedSlot;
    std::vector<Pending> pending;
    const BYTE* frame=nullptr;
    void begin(const BYTE* src){
        frame=src;
        current.assign(1<<17,{});wide.assign(1<<18,{});large.assign(1<<19,{});
        second.assign(1<<17,{});protectedSlot.assign(1<<17,{});
        for(auto& b:rows)for(auto& m:b)for(auto& row:m)row={};
        pending.clear();
    }
    bool equal(Entry item,const BYTE* p)const{
        if(!item.pos)return false;
        auto prev=frame+(item.pos-1);
        return ((MEM_readLE64(p)^MEM_readLE64(prev))&0xffffffffffffULL)==0;
    }
    void put(const BYTE* p,U64 hash){
        U32 b=U32(hash>>47);
        auto& slot=current[b];
        bool same=equal(slot,p);
        Entry value{U32(p-frame)+1,slot.stamp+1,U32(same)};
        if(!same)second[b]=slot;
        else if(slot.pos==value.pos)value.hot=slot.hot;
        slot=value;
        wide[hash>>46]=value;large[hash>>45]=value;
        auto& keep=protectedSlot[b];
        if(equal(keep,p)){value.hot=1;keep=value;}
        else if(keep.hot)keep.hot=0;
        else{value.hot=0;keep=value;}
    }
    static Row& category(Row* r,Offer o){
        // One or more intervening writes, split by whether the old
        // key had already matched at its most recent insertion.
        return r[1+2*(o.writes>1)+o.hot];
    }
    Offer offer(Entry e,const BYTE* p,const BYTE* anchor,const BYTE* end,U32 b){
        if(!equal(e,p))return {};
        const BYTE* prev=frame+(e.pos-1);
        if(prev>=p)std::abort();
        U32 d=U32(p-prev);
        const BYTE* start=p;
        while(start>anchor && start-d>frame && start[-1]==(start-d)[-1])--start;
        const BYTE* stop=p+6+ZSTD_count(p+6,prev+6,end);
        return {U32(start-frame),U32(stop-frame),d,e.hot,current[b].stamp-e.stamp};
    }
    void pair(const BYTE* p,const BYTE* anchor,const BYTE* end,U64 h,U64 g,
              U32 left,U32 right,bool rep,bool hitL,bool hitR){
        auto a=h>>47,b=g>>47;
        if(current[a].pos!=left || current[b].pos!=right ||
           equal(current[a],p)!=hitL || equal(current[b],p+1)!=hitR)std::abort();
        auto blockId=size_t(p-frame)>>17;
        if(blockId>=32)std::abort();
        for(unsigned m=0;m<4;++m){
            auto r=rows[blockId][m];
            ++r[0].pairs;
            if(rep){++r[0].repeats;continue;}
            Entry u=m==0?wide[h>>46]:m==1?large[h>>45]:m==2?second[a]:protectedSlot[a];
            Entry v=m==0?wide[g>>46]:m==1?large[g>>45]:m==2?second[b]:protectedSlot[b];
            if(hitL || hitR){
                ++r[0].direct;
                if(m==2 || equal(u,p) || equal(v,p+1))++r[0].identical;
                else ++r[0].lost;
                continue;
            }
            ++r[0].misses;
            auto x=offer(u,p,anchor,end,U32(a)),y=offer(v,p+1,anchor,end,U32(b));
            auto chosen=x.end && x.end-x.begin>=y.end-y.begin?x:y;
            if(!chosen.end)continue;
            ++r[0].gained;
            auto& group=category(r,chosen);
            ++group.gained;
            pending.push_back({&group,chosen});
        }
        put(p,h);put(p+1,g);
    }
    void close(U32 limit){
        for(auto& a:pending){
            auto& x=a.alt;
            U32 stop=std::min(limit,x.end);
            if(stop<x.begin+6)continue;
            auto n=stop-x.begin;
            if(6*n<=8+std::bit_width(x.dist+3))continue;
            ++a.row->usable;a.row->bytes+=n;
        }
        pending.clear();
    }
};
#if !defined(WALK_FIXED) || WALK_FIXED==762
static thread_local Tables trace;
extern "C" __declspec(dllexport) size_t readReuse(void* out,size_t n){
    if(n!=sizeof(trace.rows) || !trace.pending.empty())return 0;
    ZSTD_memcpy(out,trace.rows,n);
    return n;
}
#endif
}
