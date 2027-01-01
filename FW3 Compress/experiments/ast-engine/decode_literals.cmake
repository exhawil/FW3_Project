set(huf_source "${dec}/huf_decompress.c")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${huf_source}")
file(READ "${huf_source}" code)
# Only the little-endian x64 fast loops use these layouts. Keep the bit
# count on a separate load from the output symbols so the next index
# need not wait for a shift of the entire entry. Keep the shift mask.
mark("int const entry = (int)dtable[index];"
     "BYTE const* e = (BYTE const*)(dtable + index);")
mark("bits[(_stream)] <<= (entry & 0x3F);" "bits[(_stream)] <<= (e[0] & 63);")
mark("(BYTE)((entry >> 8) & 0xFF)" "e[1]")
mark("HUF_DEltX2 const entry = dtable[index];"
     "U16 const packed = MEM_read16((BYTE const*)(dtable + index) + 2);")
mark("MEM_write16(op[(_stream)], entry.sequence);" "MEM_write16(op[(_stream)], dtable[index].sequence);")
mark("(entry.nbBits) & 0x3F" "(packed & 63)")
mark("op[(_stream)] += (entry.length);" "op[(_stream)] += (packed >> 8);")
mark("if (tableLog <= HUF_DECODER_FAST_TABLELOG && maxTableLog > HUF_DECODER_FAST_TABLELOG) maxTableLog = HUF_DECODER_FAST_TABLELOG;"
     [=[if (tableLog <= HUF_DECODER_FAST_TABLELOG && maxTableLog > HUF_DECODER_FAST_TABLELOG &&
        !(maxTableLog == 12 && ast_wide_literals(wksp->rankStats, tableLog, srcSize)))
        maxTableLog = HUF_DECODER_FAST_TABLELOG;]=])
# Canonical X2 tables start with the longest code. A native 12-bit
# tree starts with a single 12-bit symbol. Leave that path untouched.
mark("if (dt[val].length==1) {"
     [=[if (dtLog == 12 && dt[val].length == 2 &&
        !(dt[0].length == 1 && dt[0].nbBits == 12)) {
        /* Only one output byte remains. Entries with the same first
         * symbol form an aligned range. Flip suffix bits until we reach
         * the prefix, then consume only that prefix, never a padded pair.
         * This object is built exclusively for little-endian x64. */
        U32 bits = 12;
        while (bits > 1 && (BYTE)dt[val ^ (1u << (12 - bits))].sequence ==
                           (BYTE)dt[val].sequence)
            --bits;
        BIT_skipBits(DStream, bits);
    } else if (dt[val].length==1) {]=])
# Enter the checked four-stream body for fixed-width literals. The
# upstream stream initialization, tail and exact end checks stay in place.
foreach(kind IN ITEMS 1 2)
    set(site "/* HUF_decompress4X${kind}_usingDTable_internal_body():")
    mark("${site}" "#include \"literal_fixed_x${kind}.h\"\n${site}")
    set(site "HUF_DecompressFastLoopFn loopFn = HUF_decompress4X${kind}_usingDTable_internal_fast_c_loop;")
    if(kind EQUAL 1)
        set(gate ast_seven_bits)
    else()
        set(gate ast_fixed_width)
    endif()
    mark("${site}" "${site}\n    if (dstSize >= 8192 && ${gate}(DTable)) return fallbackFn(dst,dstSize,cSrc,cSrcSize,DTable);")
endforeach()
mark("/* up to 16 symbols per loop (4 symbols per stream) in 64-bit mode */"
     [=[if(dstSize>=8192 && ast_seven_bits(DTable)) {
            op1=ast_seven_run(&bitD1,op1,opStart2,dt);
            op2=ast_seven_run(&bitD2,op2,opStart3,dt);
            op3=ast_seven_run(&bitD3,op3,opStart4,dt);
            op4=ast_seven_run(&bitD4,op4,oend,dt);
            endSignal=0;
        }
        /* up to 16 symbols per loop (4 symbols per stream) in 64-bit mode */]=])
mark("/* 16-32 symbols per loop (4-8 symbols per stream) */"
     [=[{
            unsigned const width=dstSize>=8192?ast_fixed_width(DTable):0;
            if(width) {
                op1=ast_fixed_run(&bitD1,op1,opStart2,dt,width);
                op2=ast_fixed_run(&bitD2,op2,opStart3,dt,width);
                op3=ast_fixed_run(&bitD3,op3,opStart4,dt,width);
                op4=ast_fixed_run(&bitD4,op4,oend,dt,width);
                endSignal=0;
            }
#include "literal_wide_x2.inc"
        }
        /* 16-32 symbols per loop (4-8 symbols per stream) */]=])
set(huf_copy "${CMAKE_CURRENT_BINARY_DIR}/ast_huf_decode.c")
file(CONFIGURE OUTPUT "${huf_copy}" CONTENT "#include <stddef.h>\n#include \"literal_width.h\"\n${code}" @ONLY)
target_include_directories(ast_avx_decode PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
probe_source(ast_avx_decode "${huf_source}" "${huf_copy}")
