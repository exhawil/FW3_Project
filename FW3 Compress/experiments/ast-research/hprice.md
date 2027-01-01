# Codec boundaries and Huffman policy, 1316–1319

The previous [suffix experiment](border.md) changed the block format.
Here all research builds keep 659's original wire format and decoder.
Local i7-12700H. Each development class has 1,000 files, 610,000,000
bytes. No changes to production or the desktop. No Silesia or competitor
remeasurement. The two byte breakdowns have different denominators and
different framing. Neither is a percentage of authorship, CPU time or
compression gains.

## 1319 | Production archive path

Build hprice-archive.cpp against the existing Release 1064 libraries
with the archive headers from src/ast. One in-memory archive per set,
one worker, numbered filenames and fixed timestamps as in digest-1064.
Read its index, restore each file in full and compare positions, final
flags and all bytes. Verify the archive sizes against digest-1064.md.
For each of 6,264 engine frames, attribute the difference between the
original size and the gap size to reference removal (tag 128). Attribute
only the remaining bytes to the embedded engine method. No double
counting. Filters are reversible, not another category of bytes.

| Class | Reference removal | Store | Standalone Match | Zstd method | LZ4 |
|---|---:|---:|---:|---:|---:|
|Easy|35,393,481|1,149|0|563,089,735|11,515,635|
|Medium|23,062,116|218,192|0|586,673,046|46,646|
|Hard|6,199,408|503,980,953|0|91,450,101|8,369,538|
|Random|0|610,000,000|0|0|0|
|Total|64,655,005|1,114,200,294|0|1,241,212,882|19,931,819|
|Share|2.650%|45.664%|0%|50.869%|0.817%|

The Zstd method describes the stored payload. On the Windows x64
production path, ast-engine/CMakeLists.txt redirects selected prefix
matchers, gap index, sequence conversion, bit writers, literal writers
and Huffman table construction to AST implementations. Conditions and
fallbacks depend on parameters, input and CPU support. Preprocessing,
archive indexing, cross-block references and I/O scheduling are separate
FW3 components. The independent Match method is implemented but was
absent in this sample. No claim that this build is the currently installed
executable or that all Zstd-method calls used every specialized routine.

## 1318 | Research 659 match finder

Count actual calls and bytes at researchSlot in dispatch.c, including
the normalized path. Compare the instrumented build against the archived
659 on every compressed byte and restore through the archived reader.
Use [1296](budget.md) for sparse record counts. No payload bytes entered
the stock fast matcher. The measured slot paths cover exactly the 314
regular input frames. The other 270 use the sparse/raw path.

| Path | Frames | Raw bytes | Packed bytes |
|---|---:|---:|---:|
|Regular|220|920,378,496|225,201,307|
|Address-normalized|94|391,896,192|151,675,454|
|Sparse with references|124|517,725,312|506,235,228|
|Verbatim|146|610,000,000|610,001,898|

The custom regular matcher received 1,312,274,688 bytes in 12,281
blocks and generated 48,299,010 matches before block fallback. Regular
frames still use Zstd framing, entropy coding and a modified decoder.
The sparse path contains 263,684 custom records and many literal gaps.
The other raw frames have zero records. Their 25% input share is not
independent compression. These figures describe 4 MiB frame tests on
the research adapter, not the multi-file application archive.

## 1316 | Literal price trace

Log the decision points inside HUF and the outer literal wrapper.
Verify each compressed frame against 659 and decode through 659.
Medium has 6,287 literal calls, 6,131 with a prior table, 5,172 passing
previous-table validation, only 115 actual repeats. There were 5,852
new tables. 228 raw literal decisions had a nonzero coding result.
At frame 92, block 10, 40,128 bytes encoded to 40,080 before the
header, but failed the minimum-gain policy. It did not fail the
initial two-window test. Trace timestamps are diagnostic only,
including hook overhead and possible preemption.

## 1317 | Isolated encoder policy changes

One rotated sweep per frame, 584 frames × 10 settings. Each result
restored with 659 and compared byte for byte. Control and unchanged
sparse frames must also match the original compressed bytes. This
is a size screen. Do not rank speed using isolated single passes.

| ID | Difference from 659 | Saved bytes | Smaller / larger frames |
|---|---|---:|---:|
|1|Skip preliminary sample|0|0 / 0|
|2|Bypass peak-frequency cutoff|0|0 / 0|
|4|Reduce literal minimum gain to 3|65,126|101 / 0|
|7|Combine 1, 2 and 4|67,219|106 / 3|
|8|Optimal Huffman depth|10,427|295 / 1|
|16|Remove early repeat preference|10,446|99 / 0|
|32|Prefer repeat through 4096 bytes|−96,840|0 / 196|
|64|Prefer any valid previous table|−10,995,151|1 / 249|
|128|Allow 12-bit depth|2,608|110 / 148|

Mode 4 saves 687 bytes on frame 92. Blind reuse is expensive even
when the alphabet fits. Test 4 and 16 together and time the common
histogram and literal writer separately before any adoption. Retain
the archived 659 until size, speed and independent inputs agree.

## Reproduce

The scratch directory is AST Bench/Temp/research1075. Each
AST Bench/research1075/<ID> stores the driver, build command,
binaries and measurements. Use the 654/decoder 15 objects from the
659 build, pinned lzbench paths and x64 clang-cl. hp1316.cmd invokes
hprice-build.ps1 with -Trace. hp1317.cmd omits it. hp1318.cmd
uses hprice-path.ps1. Build the MSVC drivers with lab<ID>.cmd.
For 1316/1317/1318 run hprice-trace/screen/path respectively with
Baseline, next659.dll and price<ID>.dll. For 1319 run hprice-archive
with Baseline alone. Check results using py -B hprice-check.py
results/<ID>.csv with results 1295 and 1296 present.
