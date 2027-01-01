// Included inside the pinned x64 four-stream X2 decoder after fixed widths.
/* Four lookups consume at most 48 bits. The sentinel at bit zero
 * survives even when the initial word has eight consumed bits. */
#define AST_X2_STEP(i) do { \
    unsigned const index=(unsigned)(bits##i>>52); \
    U16 const packed=MEM_read16((BYTE const*)(dt+index)+2); \
    MEM_write16(op##i,dt[index].sequence); \
    bits##i <<= packed & 63; \
    op##i += packed>>8; \
} while(0)
#define AST_X2_INIT(i) U64 bits##i=(bitD##i.bitContainer|1ULL)<<bitD##i.bitsConsumed
#define AST_X2_NEXT(i) do { \
    unsigned const used=ZSTD_countTrailingZeros64(bits##i); \
    bitD##i.ptr-=used>>3; \
    bits##i=(MEM_read64(bitD##i.ptr)|1ULL)<<(used&7); \
} while(0)
#define AST_X2_END(i) do { \
    bitD##i.bitsConsumed=ZSTD_countTrailingZeros64(bits##i); \
    bitD##i.bitContainer=MEM_read64(bitD##i.ptr); \
} while(0)
#define AST_X2_GROUP AST_X2_STEP(1); AST_X2_STEP(2); AST_X2_STEP(3)
if (endSignal && dtLog==12 && dstSize>=8192 &&
    length1>=16 && length2>=16 && length3>=16 && length4>=16) {
    AST_X2_INIT(1); AST_X2_INIT(2); AST_X2_INIT(3); AST_X2_INIT(4);
    for(;;) {
        // Up to seven input bytes and eight output bytes per lane.
        // Limit every stream independently, including malformed inputs.
        size_t runs=MIN(MIN(bitD1.ptr-bitD1.start,bitD2.ptr-bitD2.start),
                        MIN(bitD3.ptr-bitD3.start,bitD4.ptr-bitD4.start))/7;
        runs=MIN(runs,(size_t)MIN(MIN(opStart2-op1,opStart3-op2),MIN(opStart4-op3,oend-op4))/8);
        if(!runs) break;
        do {
            AST_X2_GROUP; AST_X2_GROUP; AST_X2_GROUP; AST_X2_GROUP;
            // Interleave the fourth chain with the other three reloads.
            AST_X2_STEP(4); AST_X2_NEXT(1); AST_X2_STEP(4); AST_X2_NEXT(2);
            AST_X2_STEP(4); AST_X2_NEXT(3); AST_X2_STEP(4); AST_X2_NEXT(4);
        } while(--runs);
    }
    // Reconstruct the original containers for the checked scalar tails.
    AST_X2_END(1); AST_X2_END(2); AST_X2_END(3); AST_X2_END(4);
    endSignal=0;
}
#undef AST_X2_STEP
#undef AST_X2_INIT
#undef AST_X2_NEXT
#undef AST_X2_END
#undef AST_X2_GROUP
