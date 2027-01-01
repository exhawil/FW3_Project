# Only the generated benchmark translation unit sees the extra histogram path.
mark("size_t const bitstreamSize = ZSTD_encodeSequences("
     "size_t const bitstreamSize = ast_write_sequences(")
mark("int ZSTD_seqToCodes(const SeqStore_t* seqStorePtr)"
     "extern size_t ast_write_sequences(void*,size_t,const FSE_CTable*,const BYTE*,const FSE_CTable*,const BYTE*,const FSE_CTable*,const BYTE*,const SeqDef*,size_t,int,int);
extern int ast_symbols(const SeqStore_t*, unsigned*);
extern size_t ast_frequency(unsigned*, unsigned*, const unsigned*);
int ZSTD_seqToCodes(const SeqStore_t* seqStorePtr)")
mark("stats.longOffsets = ZSTD_seqToCodes(seqStorePtr);"
     "unsigned ast_counts[3*(MaxSeq+1)];
    int const ast_mode = ast_symbols(seqStorePtr, ast_counts);
    stats.longOffsets = ast_mode ? 0 : ZSTD_seqToCodes(seqStorePtr);")
foreach(i RANGE 0 2)
    set(names ll of ml)
    list(GET names ${i} name)
    set(call "countWorkspace, &max, ${name}CodeTable, nbSeq, entropyWorkspace, entropyWkspSize)")
    if(i EQUAL 0)
        set(gap "")
    else()
        set(gap "\n            ")
    endif()
    set(hist "HIST_countFast_wksp(${gap}${call}")
    mark("${hist}" "ast_mode == 2 ? ast_frequency(countWorkspace, &max, ast_counts + ${i}*(MaxSeq+1)) : ${hist}")
endforeach()
