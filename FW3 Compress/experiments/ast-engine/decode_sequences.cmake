# Only the CPU-gated MSVC x64 object gets the specialized inner loops.
# The ordinary decoder and fetched sources stay untouched.
set(block_source "${engine_zstd_SOURCE_DIR}/lib/decompress/zstd_decompress_block.c")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${block_source}")
if(AST_ENGINE_BENCH AND AST_ENGINE_DIAGNOSTICS)
    set(block_source "${CMAKE_CURRENT_BINARY_DIR}/probe_decode.c")
endif()
file(READ "${block_source}" code)
set(copy_gate "if (LIKELY(sequence.offset >= WILDCOPY_VECLEN)) {")
string(REGEX MATCHALL "if \\(LIKELY\\(sequence.offset >= WILDCOPY_VECLEN\\)\\) \\{" gates "${code}")
list(LENGTH gates gate_count)
if(NOT gate_count EQUAL 2)
    message(FATAL_ERROR "Expected both regular and split-literal copy paths")
endif()
mark("${copy_gate}" [=[ZSTD_STATIC_ASSERT(WILDCOPY_OVERLENGTH >= 32);
    /* Both callers have checked oMatchEnd against the safe write limit.
     * Dictionary copies take the checked end path. Each individual
     * 32-byte transfer must be disjoint; later loads can use earlier stores. */
    if (LIKELY(sequence.offset >= 32 && op == oLitEnd)) {
        do {
            ZSTD_memcpy(op, match, 32);
            op += 32;
            match += 32;
        } while (op < oMatchEnd);
        return sequenceLength;
    }
    if (LIKELY(sequence.offset >= WILDCOPY_VECLEN)) {]=])
# Replace only the three state transitions, keeping the stream reload,
# final-sequence handling and exact end-of-stream check in the pinned code.
string(FIND "${code}" "            ZSTD_updateFseStateWithDInfo(&seqState->stateLL" begin)
string(FIND "${code}" "ZSTD_updateFseStateWithDInfo(&seqState->stateOffb" last)
if(begin LESS 0 OR last LESS begin)
    message(FATAL_ERROR "Missing sequence state transitions")
endif()
string(SUBSTRING "${code}" ${last} -1 after)
string(FIND "${after}" ";" end)
math(EXPR length "${last}+${end}+1-${begin}")
string(SUBSTRING "${code}" ${begin} ${length} transitions)
mark("${transitions}" [=[            {
                U64 const v = seqState->DStream.bitContainer;
                U32 const a = seqState->DStream.bitsConsumed + llnbBits;
                U32 const b = a + mlnbBits;
                U32 const c = b + ofnbBits;
                seqState->stateLL.state = llNext + _bzhi_u64(v >> ((0u-a)&63), llnbBits);
                seqState->stateML.state = mlNext + _bzhi_u64(v >> ((0u-b)&63), mlnbBits);
                seqState->stateOffb.state = ofNext + _bzhi_u64(v >> ((0u-c)&63), ofnbBits);
                seqState->DStream.bitsConsumed = c;
            }]=])
function(write_rep_reference)
    include("${CMAKE_CURRENT_LIST_DIR}/decode_prefix.cmake")
    file(CONFIGURE OUTPUT "${rep_reference}" CONTENT "#include <immintrin.h>\n${code}" @ONLY)
endfunction()
if(BUILD_TESTING AND NOT AST_ENGINE_DIAGNOSTICS)
    set(rep_reference "${CMAKE_CURRENT_BINARY_DIR}/ast_rep_reference.c")
    write_rep_reference()
endif()
# Keep the three recent distances in fixed slots. A zero-literal repeat
# swaps the first two slots. All other zero-bit repeats retain their order.
mark([=[offset = seqState->prevOffset[ll0];
                    seqState->prevOffset[1] = seqState->prevOffset[!ll0];]=]
     [=[size_t const delta = (seqState->prevOffset[1] ^ seqState->prevOffset[0]) & (0 - (size_t)ll0);
                    offset = seqState->prevOffset[0] ^ delta;
                    seqState->prevOffset[1] ^= delta;]=])
# With one extra bit the repeat index is 1, 2 or 3. Preserve the original
# zero-distance rejection and history updates immediately after this site.
mark("size_t temp = (offset==3) ? seqState->prevOffset[0] - 1 : seqState->prevOffset[offset];"
     [=[size_t const pick = offset == 3 ? seqState->prevOffset[0] - 1 : seqState->prevOffset[2];
                        size_t temp = offset == 1 ? seqState->prevOffset[1] : pick;]=])
if(BUILD_TESTING AND NOT AST_ENGINE_DIAGNOSTICS)
    set(prefix_reference "${CMAKE_CURRENT_BINARY_DIR}/ast_prefix_reference.c")
    file(CONFIGURE OUTPUT "${prefix_reference}" CONTENT "#include <immintrin.h>\n${code}" @ONLY)
endif()
set(block_copy "${CMAKE_CURRENT_BINARY_DIR}/ast_decode.c")
include("${CMAKE_CURRENT_LIST_DIR}/decode_prefix.cmake")
# Both fast prefix paths have 32 bytes of write slack. Leave the
# dictionary and end-of-buffer handlers, and the reference builds, intact.
set(short_copy [=[    ZSTD_overlapCopy8(&op, &match, sequence.offset);
    if (sequence.matchLength >= 96) {
        /* After the first 8 bytes, dist is a multiple of the original
         * period in [8,31]. Materialize another 48 bytes before moving
         * the source back by at most max(3*15,31) bytes. The new gap
         * is 4*dist or 2*dist, so every 32-byte transfer is disjoint. */
        size_t const dist = (size_t)(op - match);
        unsigned i;
        for (i=0; i<6; ++i) {
            ZSTD_copy8(op, match);
            op += 8;
            match += 8;
        }
        match -= dist < 16 ? 3 * dist : dist;
        do {
            ZSTD_memcpy(op, match, 32);
            op += 32;
            match += 32;
        } while (op < oMatchEnd);
        return sequenceLength;
    }
    while (op < oMatchEnd) {
        ZSTD_copy8(op, match);
        op += 8;
        match += 8;
    }
    return sequenceLength;]=])
foreach(path IN ITEMS regular split)
    string(FIND "${code}" "    ${copy_gate}" start)
    if(start LESS 0)
        message(FATAL_ERROR "Missing ${path} short prefix copy")
    endif()
    string(SUBSTRING "${code}" ${start} -1 tail)
    string(FIND "${tail}" "\n}" length)
    if(length LESS 1 OR length GREATER 1600)
        message(FATAL_ERROR "Unexpected ${path} short prefix copy")
    endif()
    string(SUBSTRING "${tail}" 0 ${length} section)
    mark("${section}" "${short_copy}")
endforeach()
file(CONFIGURE OUTPUT "${block_copy}" CONTENT "#include <immintrin.h>\n${code}" @ONLY)
probe_source(ast_avx_decode "${block_source}" "${block_copy}")
target_include_directories(ast_avx_decode PRIVATE "${dec}")
