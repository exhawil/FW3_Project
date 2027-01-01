# FW3 match coverage and literal coding, 1320–1328

Local i7-12700H, fixed development sets, 1,000 files and 610,000,000
bytes per class. No desktop runs, Silesia retuning or competitor timing.
The archive coverage experiment and the research adapter timing use
different block boundaries. They cannot be combined into one score.

## 1327–1328 | Inside Release 1064

One in-memory archive per set with one worker, repeating the exact
[1319 archive procedure](hprice.md). Each archive compared byte for
byte to a separate DLL using the untouched Release libraries. Restored
all files and checked their lengths, positions, end flags and contents.
No changes to the installed application.

1327 counts all calls. 1328 accumulates them within each engine encode,
then matches the full engine header (including the tags) and length to
the final data frames. Group 0 covers Zstd-method data frames, group 1
other retained frames, group 2 unassigned work including the index.
All calls, input sizes, matched lengths and item counts reconcile to
1327 by set and route. Only group 0 is used for the three matcher rows.
It excludes 10,835,862 paired search bytes ending in other methods and
91,560 bytes outside the file data. A Zstd frame may itself contain
literal or raw blocks. The figures measure input presented to each
search, regardless of how many matches it found.

| Stage allocated once per input byte | Bytes | % of total |
|---|---:|---:|
|AST reference removal before the engine|64,655,005|2.650|
|FW3 paired lookup in Zstd frames, route 0|671,319,831|27.513|
|Specialized upstream double-fast parser, route 1|430,856,882|17.658|
|Upstream fallback from the two entry points, route 2|138,819,942|5.689|
|Remaining Zstd frame input outside these entry points|216,227|0.009|
|LZ4|19,931,819|0.817|
|Stored verbatim after references|1,114,200,294|45.664|

The FW3 paired search preserves the upstream prefix semantics. It is
a separate implementation in prefix_pair.cpp. The compact parser
is generated from upstream code by compact_body.cmake with local
changes, so it has its own category. Of all 2,440,000,000 bytes,
the first two rows account for 30.16%, or 55.51% of 1,325,799,706
bytes excluding Store. Including the modified parser gives 47.82%
and 88.01%. Within 1,241,212,882 bytes using the Zstd method alone,
the paired and modified parsers cover 54.09% and 34.71% respectively.
These proportions describe the mix of these four sets only.

| Class | Paired input | Modified parser input | Fallback | Unassigned within Zstd |
|---|---:|---:|---:|---:|
|Easy|21,390,826|430,554,274|110,928,408|216,227|
|Medium|560,568,048|302,608|25,802,390|0|
|Hard|89,360,957|0|2,089,144|0|
|Random|0|0|0|0|

The paired search proposed 30,671,953 matches covering 363,061,237
bytes before block decisions. The FW3 literal writer also handled
258,010,387 input bytes in 12,033 successful calls in those Zstd-method
frames (including non-paired routes). That work overlaps search input.
Do not add it. Code authorship, time, final size savings, end-to-end
codec independence and shares of individual output bits are separate
questions. Zstd framing, entropy coding and decoding remain dependencies.

## 1320–1326 | Literal coding in research 659

1320 combines a three-byte literal gain threshold with normal pricing
even for small blocks (mode 20). It saves 75,641 bytes across 175 of
584 frames, with no larger frames. Savings by set are 6,116 / 61,185 /
8,340 / 0. Adding optimal depth (28) saves 86,349 bytes across 307 frames.
The additional search was only screened for size. No speed claim for 28.

1321 and 1326 replayed every captured full histogram and four-stream
write against stock functions on the same symbols and tables. Corrected
the observer's copy length from 258 entries to HUF_CTABLE_SIZE_ST(255)
(257) before 1324 and 1326. Use 1326 for the measurements. Its coverage
matches 1321. All six alternatives per operation reproduced the counts,
peak and last symbol or the exact encoded bytes. One warmup and seven
rotated rounds on every fourth frame, CPU 0. Other frames checked once.
Sum of frame and size-bin median times, excluding post-checks.

| Operation | Calls checked | Input bytes | Timed stock ms | Best change |
|---|---:|---:|---:|---:|
|Histogram|11,294|230,279,049|14.710|−2.10% with four contiguous quarters and 16-bit rows|
|Four-stream write|10,730|207,826,645|16.994|−8.31% with Release literal_bits.cpp|

The new six-symbol adaptive writer saved 6.84%. The existing Release
writer was slower below 1 KiB, so 1322 uses it only above that limit
(including 1 KiB) with room for the maximum encoded length plus tail
stores. Histogram mode 3 widens lanes before summing. These are x64
AVX2 experiments using a pinned table layout.

1322 combines those two kernels with fixed mode 20. 1323 uses the
same policy and stock kernels. Both match the dynamic mode 20 bytes
on all 584 frames. The archived 659 decoder reads every 1322 frame
and vice versa. Checksum damage rejected. Total 1,493,038,246 bytes
versus 1,493,113,887 in 659, a 0.0051% reduction.

1323 timing uses memory, 4 MiB frames, FIFO queue, one warmup, rotating
three-way order, six rounds pinned to one P-core or nine with 20 workers
scheduled by Windows. Wall time includes queue barriers. Reading files
and comparing output are outside timing. Each pair is median encode /
decode in milliseconds. Process peak includes all three adapters and
verification buffers, unsuitable for per-codec memory comparisons.

| Class / workers | 659 | 1322 | 1323 |
|---|---:|---:|---:|
|Easy / 1|587.942 / 234.224|587.063 / 234.493|577.838 / 239.595|
|Easy / 20|64.879 / 36.937|63.646 / 36.786|64.357 / 36.527|
|Medium / 1|1461.456 / 517.276|1480.810 / 518.160|1507.345 / 534.394|
|Medium / 20|174.180 / 63.784|177.728 / 62.354|176.482 / 63.426|

1324 exercises 2,688 histogram comparisons, 31,416 writer comparisons
with minimum and insufficient capacity, and 540 guarded frames including
constant inputs, irregular lengths and long matches. Tests both decoders,
short outputs, damaged checksums and truncated inputs. 1325 uses ten
additional files (four DLLs, two XML files and four libraries, 38,669,834
bytes, excluding previous holdout hashes). Five smaller and five unchanged.
8,191,104 to 8,185,585 bytes. Sum of per-file single-worker medians in
659 / 1322 / 1323 order, encode 68.417 / 68.735 / 69.206 ms and decode
25.220 / 26.342 / 25.788 ms. Small sample, several related libraries.

Keep 659. The isolated speedups do not consistently survive full encode.
Avoid further writer unrolling without evidence. The 110.9 MB of easy
fallback and 430.6 MB of derived-parser input identify where a new
independent search could affect a material amount of work. First trace
parameter distributions, matches and time separately from literal coding.

## Reproduction

Use AST Bench/Temp/research1075 for scratch and AST Bench/research1075/ID
for archived commands, sources, DLLs, drivers and raw results. Keep the
pinned 659 objects and library builds. Run hp1321.cmd with -Capture
-Fixed 20, hp1322.cmd with -Fixed 20 -Hist 3 -Write 1 and hp1323.cmd
with -Fixed 20. Use lab<ID>.cmd with the x64 MSVC environment. For
1320–1326 pass Baseline and next659.dll first, then these arguments.

| ID | Driver after hprice- | Extra arguments |
|---|---|---|
|1320|screen|price1317.dll 20 28|
|1321, 1326|replay|price1321.dll|
|1322|verify|price1322.dll price1317.dll price1323.dll|
|1323|speed|price1322.dll price1323.dll|
|1324|edge|price1321.dll price1322.dll price1323.dll|
|1325|speed|price1322.dll price1323.dll and files from hold1325.csv in order, verify hashes first|

For 1327/1328 use lab1327.cmd or lab1328.cmd and run hprice-count.exe
with Baseline only. Before building 1328 generate hprice-tracked.cpp with
hprice-track.ps1 -Engine pointing at experiments/ast-engine. Use the
unaltered records956 Release libraries in hprice-origin.dll. Validate
with py -B hprice-check.py results/<ID>.csv in the research tree with
the prior results present.
