// AST's 64-bit sequence writer. Keep the upstream FSE state transitions
// and the exact wire order. Only dependency chains between fields change.
extern "C" {
#include "compress/zstd_compress_sequences.h"
decltype(ZSTD_encodeSequences) ast_bitstream;
}

namespace {
// Each transition emits at most its table log. Seven bits can remain
// after a flush, leaving 30 extra bits that always fit without flushing.
constexpr unsigned stateBits=LLFSELog+MLFSELog+OffFSELog;
constexpr unsigned safeExtra=56-stateBits;
static_assert(stateBits<56 && MaxLLBits+MaxMLBits+MaxOff<=63);
// Include the final three states instead of the first transition.
// Leave eight bytes for a full store. The end marker is still checked.
constexpr size_t bytesPerSequence=(stateBits+MaxLLBits+MaxMLBits+MaxOff+7)/8;
inline bool hasRoom(size_t cap,size_t n) {
    return cap>=8 && n<=(cap-8)/bytesPerSequence;
}
// The pinned FSE state table contains U16 entries. Keep the transition
// arithmetic in 32 bits, including the signed table displacement.
inline void emitState(BIT_CStream_t& out,FSE_CState_t& state,unsigned code) {
    const auto& symbol=static_cast<const FSE_symbolCompressionTransform*>(state.symbolTT)[code];
    const auto value=U32(state.value);
    const auto bits=(value+symbol.deltaNbBits)>>16;
    const int index=int(value>>bits)+symbol.deltaFindState;
    state.value=static_cast<const U16*>(state.stateTable)[index];
    BIT_addBits(&out,value,bits);
}
template<bool split,bool reserved=false,bool narrow=false>
size_t writeBits(void* dst,size_t cap,const FSE_CTable* mt,const BYTE* mc,
        const FSE_CTable* ot,const BYTE* oc,const FSE_CTable* lt,const BYTE* lc,
        const SeqDef* seq,size_t n) {
    BIT_CStream_t out;
    if(cap<=sizeof(out.bitContainer))return ERROR(dstSize_tooSmall);
    if(ERR_isError(BIT_initCStream(&out,dst,cap)))return ERROR(dstSize_tooSmall);
    FSE_CState_t m,o,l;
    FSE_initCState2(&m,mt,mc[n-1]);
    FSE_initCState2(&o,ot,oc[n-1]);
    FSE_initCState2(&l,lt,lc[n-1]);
    // First sequence has no FSE output. At most 16+16+31 bits.
    BIT_addBits(&out,seq[n-1].litLength,LL_bits[lc[n-1]]);
    BIT_addBits(&out,seq[n-1].mlBase,ML_bits[mc[n-1]]);
    BIT_addBits(&out,seq[n-1].offBase,oc[n-1]);
    BIT_flushBits(&out);
    for(size_t i=n-1;i--;) {
        const unsigned a=LL_bits[lc[i]],b=ML_bits[mc[i]],c=oc[i];
        auto extra=[&] { return BIT_getLowerBits(seq[i].litLength,a)
                    | (BIT_getLowerBits(seq[i].mlBase,b)<<a)
                    | (BIT_getLowerBits(seq[i].offBase,c)<<(a+b)); };
        const auto early=narrow?0:extra();
        if constexpr(narrow) {
            emitState(out,o,c);
            emitState(out,m,mc[i]);
            emitState(out,l,lc[i]);
        } else if constexpr(split) {
            BIT_CStream_t x{},y{},z{};
            FSE_encodeSymbol(&x,&o,oc[i]);
            FSE_encodeSymbol(&y,&m,mc[i]);
            FSE_encodeSymbol(&z,&l,lc[i]);
            const auto states=x.bitContainer | (y.bitContainer<<x.bitPos)
                            | (z.bitContainer<<(x.bitPos+y.bitPos));
            out.bitContainer|=states<<out.bitPos;
            out.bitPos+=x.bitPos+y.bitPos+z.bitPos;
        } else {
            FSE_encodeSymbol(&out,&o,oc[i]);
            FSE_encodeSymbol(&out,&m,mc[i]);
            FSE_encodeSymbol(&out,&l,lc[i]);
        }
        // Decide from the codes alone, independently of the FSE states.
        const unsigned width=a+b+c;
        if(width>safeExtra) {
            BIT_flushBits(&out);
            if(width>56) {
                BIT_addBits(&out,seq[i].litLength,a);
                BIT_addBits(&out,seq[i].mlBase,b);
                BIT_flushBits(&out);
                BIT_addBits(&out,seq[i].offBase,c);
                BIT_flushBits(&out);
                continue;
            }
        }
        out.bitContainer|=(narrow?extra():early)<<out.bitPos;
        out.bitPos+=width;
        if constexpr(reserved)BIT_flushBitsFast(&out);
        else BIT_flushBits(&out);
    }
    FSE_flushCState(&out,&m);
    FSE_flushCState(&out,&o);
    FSE_flushCState(&out,&l);
    auto bytes=BIT_closeCStream(&out);
    return bytes?bytes:ERROR(dstSize_tooSmall);
}
}
extern "C" size_t ast_bitstream(void* dst,size_t cap,const FSE_CTable* mt,const BYTE* mc,
        const FSE_CTable* ot,const BYTE* oc,const FSE_CTable* lt,const BYTE* lc,
        const SeqDef* seq,size_t n,int reserve,int split) {
#ifdef AST_FIXED_WRITER
    // Ordinary build: the final two ABI arguments are longOffsets and
    // bmi2, not experiment switches. The baseline dispatcher checks them.
    (void)reserve;
    (void)split;
    if(hasRoom(cap,n))return writeBits<false,true,true>(dst,cap,mt,mc,ot,oc,lt,lc,seq,n);
    return writeBits<false,false,true>(dst,cap,mt,mc,ot,oc,lt,lc,seq,n);
#else
    if(split==2)return writeBits<false,false,true>(dst,cap,mt,mc,ot,oc,lt,lc,seq,n);
    if(reserve && hasRoom(cap,n))
        return writeBits<false,true>(dst,cap,mt,mc,ot,oc,lt,lc,seq,n);
    return (split?writeBits<true>:writeBits<false>)(dst,cap,mt,mc,ot,oc,lt,lc,seq,n);
#endif
}
