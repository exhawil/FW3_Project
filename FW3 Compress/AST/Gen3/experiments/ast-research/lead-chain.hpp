#pragma once
namespace orbit {
// Fuse successive exact boundary matches. Never change a table on failure.
// The normal parser consumes the first non-hit or repeat at the exit.
template<unsigned bits,unsigned mode>
static __forceinline const BYTE* follow(const BYTE* base,const BYTE* p,const BYTE* end,
    U32 lo,U32* wide,U32* slim,SeqStore_t* seq,U32& a,U32& b){
    static_assert(bits==15 || bits==17);
    const auto big=[](U64 w){return ZSTD_hash8(w,bits,0);};
    const auto key=[](U64 w){return bits==15?ZSTD_hash6(w,13,0):ZSTD_hash5(w,13,0);};
    const auto index=[&](const BYTE* q){
        auto w=MEM_readLE64(q);wide[big(w)]=slim[key(w)]=U32(q-base);
    };
    while(end-p>=((mode&2)?24:9)){
        const U32 here=U32(p-base);
        const auto word=MEM_readLE64(p);
        const auto h=big(word);
        const U32 old=wide[h];
        const bool valid=(old>lo)&(old<here);
        const auto q=base+(valid?old:lo);
        bool repeated=(MEM_readLE32(p)==MEM_readLE32(p-b)) & (b!=0);
        repeated|=(U32(word>>8)==MEM_readLE32(p+1-a)) & (a!=0);
        size_t length;
        if constexpr(mode&2){
            unsigned mask=unsigned(_mm_movemask_epi8(fw3::ast::engine::detail::same16(p,q)))^65535u;
            if(!valid || repeated || (mask&255))break;
            length=mask?std::countr_zero(mask):16+fw3::ast::engine::detail::prefixLength(p+16,q+16,end);
        }else{
            const bool full=word==MEM_readLE64(q);
            if((!valid)|repeated|(!full))break;
            if constexpr(mode&4)length=8+ZSTD_count(p+8,q+8,end);
            else length=8+fw3::ast::engine::detail::prefixLength(p+8,q+8,end);
        }
        wide[h]=slim[key(word)]=here;
        b=a;a=here-old;
        ZSTD_storeSeqOnly(seq,0,OFFSET_TO_OFFBASE(a),length);
        const auto next=p+length;
        if(end-next<8)return next;
        index(p+1);index(p+2);
        const auto tail=MEM_readLE64(next-2);
        wide[big(tail)]=U32(next-base)-2;
        slim[key(tail>>8)]=U32(next-base)-1;
        p=next;
    }
    return p;
}
}
