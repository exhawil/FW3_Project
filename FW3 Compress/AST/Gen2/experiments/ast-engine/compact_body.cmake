# Keep the pinned parser's insertion order, repetition updates and tie breaking.
# Generate only the specialized no-dictionary body in the build directory.
function(ast_compact_body)
    set(src "${engine_zstd_SOURCE_DIR}/lib/compress/zstd_double_fast.c")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${src}")
    file(READ "${src}" original)
    string(FIND "${original}" "#include" notice_end)
    set(signature "FORCE_INLINE_TEMPLATE\nZSTD_ALLOW_POINTER_OVERFLOW_ATTR\nsize_t ZSTD_compressBlock_doubleFast_")
    string(FIND "${original}" "${signature}noDict_generic(" start)
    string(FIND "${original}" "${signature}dictMatchState_generic(" stop)
    if(notice_end LESS 0 OR start LESS notice_end OR stop LESS start)
        message(FATAL_ERROR "Missing pinned double-fast parser boundaries")
    endif()
    string(SUBSTRING "${original}" 0 ${notice_end} notice)
    math(EXPR length "${stop}-${start}")
    string(SUBSTRING "${original}" ${start} ${length} code)
    mark("const U32 hBitsL = cParams->hashLog;" "const U32 hBitsL = 15;")
    mark("const U32 hBitsS = cParams->chainLog;" "const U32 hBitsS = 13;")
    # ip1 is checked against iend - HASH_READ_SIZE before every iteration.
    # Carry the word on a miss, never a table entry across an insertion.
    mark("size_t hl0;" "U64 word; size_t hl0;")
    mark("hl0 = ZSTD_hashPtr(ip, hBitsL, 8);" "word = MEM_readLE64(ip); hl0 = ZSTD_hash8(word, hBitsL, 0);")
    mark("const size_t hs0 = ZSTD_hashPtr(ip, hBitsS, mls);"
         "const U64 nextWord = MEM_readLE64(ip1); const size_t hs0 = ZSTD_hash6(word, hBitsS, 0);")
    mark("hl1 = ZSTD_hashPtr(ip1, hBitsL, 8);" "hl1 = ZSTD_hash8(nextWord, hBitsL, 0);")
    mark("== MEM_read32(ip+1)" "== (U32)(word >> 8)")
    mark("== MEM_read64(ip)" "== word")
    mark("MEM_read32(matchs0_safe) == MEM_read32(ip)" "MEM_read32(matchs0_safe) == (U32)word")
    mark("hl0 = hl1;" "word = nextWord; hl0 = hl1;")
    mark("ZSTD_storeSeq(seqStore, 0, anchor, iend, REPCODE1_TO_OFFBASE, rLength);"
         "ZSTD_storeSeqOnly(seqStore, 0, REPCODE1_TO_OFFBASE, rLength);")
    mark("PREFETCH_L1(ip1 + 64);" "")
    mark("PREFETCH_L1(ip1 + 128);" "")
    mark("ZSTD_count(" "AST_COMPACT_COUNT(")
    # Only a first-probe hit can still be at anchor. The stride is one,
    # no backwards extension is possible, and there are no literals.
    # Insert the next key after the current one even on a hash collision.
    set(long_count "mLength = AST_COMPACT_COUNT(ip+8, matchl0+8, iend) + 8;")
    mark("${long_count}" "if (ip == anchor) {
                        hashLong[hl1] = curr + 1;
                        offset_2 = offset_1;
                        offset_1 = curr - idxl0;
                        ${long_count}
                        ZSTD_storeSeqOnly(seqStore, 0, OFFSET_TO_OFFBASE(offset_1), mLength);
                        goto _match_stored;
                    }
                    ${long_count}")
    file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/compact_body.inc" CONTENT "${notice}${code}" @ONLY)
endfunction()
ast_compact_body()
