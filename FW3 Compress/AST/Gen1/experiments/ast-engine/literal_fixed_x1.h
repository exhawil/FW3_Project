// The pinned X1 table is ordered by decreasing code length. Both
// endpoints must be seven bits. The four suffix bits only select
// identical copies of the same symbol in the 11-bit lookup table.
static int ast_seven_bits(const HUF_DTable* table) {
    const HUF_DEltX1* dt=(const HUF_DEltX1*)(table+1);
    DEBUG_STATIC_ASSERT(sizeof(HUF_DEltX1)==2 && offsetof(HUF_DEltX1,byte)==1);
    return HUF_getDTableDesc(table).tableLog==11 && dt[0].nbBits==7 && dt[2047].nbBits==7;
}

// Consume 56 bits at a time. A full word starts with at most eight
// consumed bits, and a short initial word has ptr == start (count zero).
static BYTE* ast_seven_run(BIT_DStream_t* in,BYTE* op,BYTE* end,const HUF_DEltX1* dt) {
    size_t const count=MIN((size_t)(end-op)/8,(size_t)(in->ptr-in->start)/7);
    size_t i;
    if(!count)return op;
    for(i=0;i<count;++i) {
        U64 const v=MEM_read64(in->ptr)<<in->bitsConsumed;
        unsigned j;
        for(j=0;j<8;++j)op[j]=dt[((v>>(57-7*j))&127)<<4].byte;
        in->ptr-=7;
        op+=8;
    }
    in->bitContainer=MEM_read64(in->ptr);
    return op;
}
