#pragma once
// Private instrumented parser. Replay the same writes at one byte less.
// A slot id describes where the actual selected match came from.
namespace prefixAudit {
struct Totals {
    U64 probes,rep,direct,miss,retained,lost,newShort,newBack,newFull,newNear,
        addedBytes,lostBytes,writes[4],used[4],bytes[4];
};
struct State {
    std::vector<U32> shadow;
    std::vector<BYTE> origin;
    Totals s{};
    void begin(){
        shadow.assign(1u<<18,0);origin.assign(1u<<18,0);s={};
    }
    template<unsigned width> static unsigned slot(const BYTE* p){
        return unsigned(((MEM_readLE64(p)*prime7bytes)<<(64-8*width))>>46);
    }
    template<unsigned width>void put(const BYTE* p,const BYTE* frame,size_t cell,unsigned id){
        shadow[slot<width>(p)]=U32(p-frame)+1;
        origin[cell]=BYTE(id);++s.writes[id];
    }
    template<unsigned width>
    void pair(const BYTE* frame,const BYTE* first,const BYTE* p,const BYTE* anchor,const BYTE* end,
              size_t l,size_t r,bool rep,bool left,bool right,U32 distance){
        ++s.probes;
        if(rep){++s.rep;return;}
        const bool found=left||right;
        size_t actual=0;
        if(found){
            ++s.direct;
            auto id=origin[left?l:r];
            ++s.used[id];
            auto at=p+!left;
            actual=width+1+ZSTD_count(at+width+1,at+width+1-distance,end);
            while(at>anchor && at-distance>first && at[-1]==(at-distance)[-1]){--at;++actual;}
            s.bytes[id]+=actual;
        }else ++s.miss;
        size_t best=0;
        bool back=false,full=false,nearby=false,kept=false;
        for(unsigned j=0;j<2;++j){
            auto at=p+j;
            const auto pos=shadow[slot<width>(at)];
            if(!pos)continue;
            auto old=frame+(pos-1);
            if(old<first || old>=at || ((MEM_readLE64(old)^MEM_readLE64(at))&((U64(1)<<(8*width))-1)))continue;
            auto d=at-old;
            kept|=found && d==distance && j==!left;
            size_t len=width+ZSTD_count(at+width,old+width,end);
            best=std::max(best,len);
            back|=at>anchor && old>first && at[-1]==old[-1];
            full|=len>width;
            nearby|=d<=4096;
        }
        if(found){
            if(kept)++s.retained;
            else{++s.lost;if(actual>best)s.lostBytes+=actual-best;}
        }else if(best){
            ++s.newShort;s.newBack+=back;s.newFull+=full;
            s.newNear+=nearby;s.addedBytes+=best;
        }
    }
};
static thread_local State state;
#ifndef WALK_FIXED
extern "C" __declspec(dllexport) size_t getPrefix(U64* dst,size_t n){
    if(n!=sizeof(Totals))return 0;
    ZSTD_memcpy(dst,&state.s,n);return n;
}
#endif
}
