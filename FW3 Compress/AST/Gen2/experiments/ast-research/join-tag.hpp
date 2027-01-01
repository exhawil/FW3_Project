#pragma once
// A frame spans at most 2^22 bytes. All indexed positions have
// at least eight readable bytes left. The top ten bits can reject
// stale candidates before making either dependent source load.
namespace joined {
template<unsigned bits,unsigned variant>
size_t tagged(ZSTD_MatchState_t* m,SeqStore_t* s,U32* rep,const void* data,size_t n,
              U32* wide,const BYTE* frame){
    const BYTE* start=static_cast<const BYTE*>(data);
    const BYTE* end=start+n;
    const BYTE* base=m->window.base;
    const BYTE* floor=base+ZSTD_getLowestPrefixIndex(m,U32(end-base),m->cParams.windowLog);
    const BYTE* p=start+(start==floor);
    const BYTE* anchor=start;
    U32* slim=wide+(1u<<bits);
    auto big=[](U64 v){return ZSTD_hash8(v,bits,0);};
    auto tiny=[](U64 v){return bits==15?ZSTD_hash6(v,13,0):ZSTD_hash5(v,13,0);};
    auto stamp=[](U64 v){
        if constexpr(variant==1)return 0u;
        // The secondary table only promises four bytes of equality.
        if constexpr(variant==3 || variant==5)return (U32(v)*2654435761u)&0xffc00000u;
        return U32(v)<<22;
    };
    auto index=[&](const BYTE* q){
        auto v=MEM_readLE64(q);
        wide[big(v)]=slim[tiny(v)]=U32(q-frame)|stamp(v);
    };
    auto store=[&](size_t ll,U32 distance,size_t length){
        if(ll<=8){
            static_assert(WILDCOPY_OVERLENGTH>=8);
            // Every gap begins at or before a probe with 9 bytes left.
            std::memcpy(s->lit,anchor,8);s->lit+=ll;
            ZSTD_storeSeqOnly(s,ll,OFFSET_TO_OFFBASE(distance),length);
        }else ZSTD_storeSeq(s,ll,anchor,end,OFFSET_TO_OFFBASE(distance),length);
    };
    using fw3::ast::engine::detail::prefixLength;
    U32 a=rep[0]<=size_t(p-floor)?rep[0]:0;
    U32 b=rep[1]<=size_t(p-floor)?rep[1]:0;
    const U32 absent=a?0:rep[0];
    while(end-p>=9){
        auto word=MEM_readLE64(p),look=MEM_readLE64(p+1);
        U32 span=U32(p-floor),code=U32(p-frame)|stamp(word);
        auto j=big(word),k=tiny(word);
        U32 dx=code-wide[j],dy=code-slim[k];
        wide[j]=slim[k]=code;
        const BYTE* stop;
        if((a!=0)&(U32(look)==MEM_readLE32(p+1-a))){
            stop=p+5+prefixLength(p+5,p+5-a,end);
            store(size_t(p+1-anchor),a,size_t(stop-p-1));
        }else{
            // Keys with another tag differ by at least the distance
            // back to the frame start, even across unsigned wrap.
            auto valid=[&](U32 d){return (d!=0)&(d<span);};
            if constexpr(variant>=4){
                if(!(valid(dx)|valid(dy)))goto miss;
            }
            U32 x=valid(dx)?dx:0,y=valid(dy)?dy:0;
            bool full,part;
            if constexpr(variant==6){
                full=x && MEM_readLE64(p-x)==word;
                part=!full && y && MEM_readLE32(p-y)==U32(word);
            }else{
                full=(MEM_readLE64(p-x)==word)&(x!=0);
                part=(MEM_readLE32(p-y)==U32(word))&(y!=0);
            }
            if(!full && !part)goto miss;
            auto left=p;
            U32 d;
            if(full){
                d=x;stop=p+8+prefixLength(p+8,p+8-d,end);
            }else{
                d=y;
                U32 z=(U32(p+1-frame)|stamp(look))-wide[big(look)];
                stop=p+4+prefixLength(p+4,p+4-d,end);
                if(z && z<=span && MEM_readLE64(p+1-z)==look){
                    auto next=p+9+prefixLength(p+9,p+9-z,end);
                    if(next-stop>1){left=p+1;d=z;stop=next;}
                }
            }
            b=a;a=d;
            while(left>anchor && left-d>floor && left[-1]==(left-d)[-1])--left;
            store(size_t(left-anchor),d,size_t(stop-left));
        }
        anchor=stop;
        if(end-stop<8)break;
        index(p+1);
        if(end-p>=10)index(p+2);
        {
            auto tail=MEM_readLE64(stop-2);
            wide[big(tail)]=U32(stop-2-frame)|stamp(tail);
            slim[tiny(tail>>8)]=U32(stop-1-frame)|stamp(tail>>8);
        }
        while(end-anchor>=8 && ((b!=0)&(MEM_readLE32(anchor)==MEM_readLE32(anchor-b)))){
            size_t len=4+prefixLength(anchor+4,anchor+4-b,end);
            index(anchor);std::swap(a,b);
            ZSTD_storeSeqOnly(s,0,OFFSET_TO_OFFBASE(a),len);
            anchor+=len;
        }
        p=anchor;
        continue;
miss:
        auto skip=1+((p-anchor)>>8);
        if(end-p<=skip)break;
        p+=skip;
    }
    if(b)rep[1]=b;else if(absent && a)rep[1]=absent;
    if(a)rep[0]=a;
    return size_t(end-anchor);
}
}
