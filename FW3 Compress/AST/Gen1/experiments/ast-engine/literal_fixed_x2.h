// Included after the pinned X2 decoder types, MSVC x64 only.
// Canonical entries run from longest code to shortest. At the two
// extremes a pair consists of two longest or two shortest codes.
// Equal lengths at both ends therefore imply a fixed-width alphabet.
static unsigned ast_fixed_width(const HUF_DTable* table) {
    U32 const log=HUF_getDTableDesc(table).tableLog;
    const HUF_DEltX2* dt=(const HUF_DEltX2*)(table+1);
    DEBUG_STATIC_ASSERT(sizeof(HUF_DEltX2)==4 && offsetof(HUF_DEltX2,nbBits)==2 &&
                        offsetof(HUF_DEltX2,length)==3);
    if(log==11 || log==12) {
        HUF_DEltX2 const first=dt[0],last=dt[(1u<<log)-1];
        if(first.length!=last.length || first.nbBits!=last.nbBits)return 0;
        if(first.length==2) {
            if(log==12 && first.nbBits==12)return 6;
            if(log==11 && (first.nbBits==8 || first.nbBits==10))return first.nbBits/2;
        }
    }
    return 0;
}

// Eight symbols advance by exactly width bytes without changing the
// bit alignment. Leave the final partial word to HUF_decodeStreamX2.
FORCE_INLINE_TEMPLATE BYTE* ast_fixed_run(BIT_DStream_t* in,BYTE* op,BYTE* end,
                           const HUF_DEltX2* dt,unsigned width) {
    size_t const count=MIN((size_t)(end-op)/8,(size_t)(in->ptr-in->start)/width);
    size_t i;
    if(!count)return op;
    for(i=0;i<count;++i) {
        U64 const v=MEM_read64(in->ptr)<<in->bitsConsumed;
        unsigned j;
        unsigned const log=width==6?12:11;
        for(j=0;j<4;++j) {
            U32 const idx=(U32)((v<<(2*width*j))>>(64-log));
            MEM_write16(op+2*j,dt[idx].sequence);
        }
        in->ptr-=width;
        op+=8;
    }
    in->bitContainer=MEM_read64(in->ptr);
    return op;
}
