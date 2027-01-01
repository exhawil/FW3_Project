#pragma once
// After a match, test the next exact boundary before scanning literal gaps.
// Both indexes contain only positions that were left behind.
namespace orbit {
template<unsigned bits,unsigned policy>
size_t dense(ZSTD_MatchState_t* ms,SeqStore_t* seq,U32* rep,const void* src,size_t n){
    auto base=ms->window.base;
    const auto first=static_cast<const BYTE*>(src),end=first+n;
    const auto low=ZSTD_getLowestPrefixIndex(ms,U32(end-base),ms->cParams.windowLog);
    const auto floor=base+low;
    auto wide=ms->hashTable,shorts=ms->chainTable;
    const auto sh=[](U64 v){return bits==15?ZSTD_hash6(v,13,0):ZSTD_hash5(v,13,0);};
    const auto wh=[](U64 v){return ZSTD_hash8(v,bits,0);};
    const auto mark=[&](const BYTE* q){
        const U64 w=MEM_readLE64(q);
        wide[wh(w)]=shorts[sh(w)]=U32(q-base);
    };
    auto count=[&](const BYTE* x,const BYTE* y){
        if constexpr(policy&4)return fw3::ast::engine::detail::prefixLength(x,y,end);
        else return ZSTD_count(x,y,end);
    };
    U32 a=rep[0],b=rep[1];
    auto anchor=first;
    auto p=first+(first==floor);
    while(end-p>=9){
        const U32 cur=U32(p-base);
        const U64 word=MEM_readLE64(p);
        const auto k=wh(word),h=sh(word);
        const auto far=wide[k],nearby=shorts[h];
        wide[k]=shorts[h]=cur;
        auto left=p;
        const BYTE* from=nullptr;
        const BYTE* stop;
        const U32 distance=cur-low;
        const bool recent=a && a<=distance && U32(word>>8)==MEM_readLE32(p+1-a);
        if(recent){
            stop=p+5+count(p+5,p+5-a);
            ZSTD_storeSeq(seq,size_t(p+1-anchor),anchor,end,REPCODE1_TO_OFFBASE,size_t(stop-p-1));
        }else if(far>low && far<cur && word==MEM_readLE64(base+far)){
            b=a;a=cur-far;
            from=base+far;
            stop=p+8+count(p+8,from+8);
            if(p==anchor){
                ZSTD_storeSeqOnly(seq,0,OFFSET_TO_OFFBASE(a),size_t(stop-p));
            }else{
                while(left>anchor && from>floor && left[-1]==from[-1]){--left;--from;}
                ZSTD_storeSeq(seq,size_t(left-anchor),anchor,end,OFFSET_TO_OFFBASE(a),size_t(stop-left));
            }
        }else if(nearby>low && nearby<cur && U32(word)==MEM_readLE32(base+nearby)){
            from=base+nearby;
            const U64 look=MEM_readLE64(p+1);
            auto f=wide[wh(look)];
            stop=p+4+count(p+4,from+4);
            if(f>low && f<=cur && MEM_readLE64(base+f)==look){
                auto alt=p+9+count(p+9,base+f+8);
                if(alt-stop>1){stop=alt;left=p+1;from=base+f;}
            }
            b=a;a=U32(left-from);
            while(left>anchor && from>floor && left[-1]==from[-1]){--left;--from;}
            ZSTD_storeSeq(seq,size_t(left-anchor),anchor,end,OFFSET_TO_OFFBASE(a),size_t(stop-left));
        }else{
            auto step=1+((p-anchor)>>8);
            if(end-p<=step)break;
            p+=step;continue;
        }
        anchor=stop;
        if(end-stop<8)break;
        if constexpr(!(policy&2))mark(p+2);
        if constexpr(policy&1)wide[wh(MEM_readLE64(p+1))]=cur+1;
        else mark(p+1);
        if constexpr(policy&8)mark(stop-1);
        else {
            wide[wh(MEM_readLE64(stop-2))]=U32(stop-2-base);
            shorts[sh(MEM_readLE64(stop-1))]=U32(stop-1-base);
        }
        while(end-anchor>=8 && b && b<=size_t(anchor-floor) && MEM_readLE32(anchor-b)==MEM_readLE32(anchor)){
            auto len=4+count(anchor+4,anchor+4-b);
            mark(anchor);std::swap(a,b);
            ZSTD_storeSeqOnly(seq,0,REPCODE1_TO_OFFBASE,len);
            anchor+=len;
        }
        p=anchor;
    }
    rep[0]=a;rep[1]=b;
    return size_t(end-anchor);
}
}
