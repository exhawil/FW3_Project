/* Fragment compiled inside the local Zstd sequence encoder. The native
   prologue/epilogue handle the first command and FSE state trailers. */
typedef struct { U32 bits, n; } AstField;
FORCE_INLINE_TEMPLATE AstField astAdvance(FSE_CState_t* s,U32 symbol,unsigned narrow){
    const FSE_symbolCompressionTransform x=((const FSE_symbolCompressionTransform*)s->symbolTT)[symbol];
    const U16* table=(const U16*)s->stateTable;
    const U32 v=(U32)s->value;
    const U32 n=narrow ? (v+x.deltaNbBits)>>16 : (U32)((s->value+x.deltaNbBits)>>16);
    const AstField field={v&((1u<<n)-1),n};
    s->value=table[(int)(v>>n)+x.deltaFindState];
    return field;
}
FORCE_INLINE_TEMPLATE void astWrite(BIT_CStream_t* stream,FSE_CState_t* of,FSE_CState_t* ml,
        FSE_CState_t* ll,SeqDef seq,U32 oc,U32 mc,U32 lc,unsigned mode){
    const U32 mb=ML_bits[mc],lb=LL_bits[lc],payload=lb+mb+oc;
    const unsigned fast=mode>=5;
    const AstField a=astAdvance(of,oc,mode==3 || mode>=6);
    const AstField b=astAdvance(ml,mc,mode==3 || mode>=6);
    const AstField c=astAdvance(ll,lc,mode==3 || mode>=6);
    const U32 header=a.bits|((b.bits|(c.bits<<b.n))<<a.n);
    const U32 hn=a.n+b.n+c.n;
    const U64 off=BIT_getLowerBits(seq.offBase,oc);
    U64 tail;
    if(mode==7 && (lb|mb)==0)tail=off;
    else if(mode==4 || mode==8){
        tail=BIT_getLowerBits(seq.litLength,lb) |
             (BIT_getLowerBits(seq.mlBase,mb)<<lb) | (off<<(lb+mb));
    }else{
        tail=BIT_getLowerBits(seq.litLength,lb) |
             ((BIT_getLowerBits(seq.mlBase,mb)|(off<<mb))<<lb);
    }
    /* At entry 0..7 bits remain. At most 26 header bits and 63
       payload bits. Never shift by 64 or let a flush discard data. */
    if(UNLIKELY((mode==1 || mode==5?payload+hn:payload+26)>56)){
        BIT_addBitsFast(stream,header,hn);
        BIT_flushBits(stream);
        if(UNLIKELY(payload>56)){
            BIT_addBitsFast(stream,tail&((1ULL<<(lb+mb))-1),lb+mb);
            BIT_flushBits(stream);
            BIT_addBitsFast(stream,off,oc);
        }else BIT_addBitsFast(stream,tail,payload);
    }else{
        BIT_addBitsFast(stream,header|(tail<<hn),hn+payload);
    }
    if(fast)BIT_flushBitsFast(stream);
    else BIT_flushBits(stream);
}
#ifndef AST_STREAM_FIXED
static __declspec(thread) unsigned astStream;
__declspec(dllexport) void setStream(unsigned mode){astStream=mode;}
#else
#define astStream AST_STREAM_FIXED
#endif
