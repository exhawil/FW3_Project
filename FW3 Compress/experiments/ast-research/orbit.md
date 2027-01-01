# Independent dual-index search, 1329–1346

The x64 Windows diagnostic runs the Release 1064 AST archive path on the
local i7-12700H. It replaces only selected no-dictionary search calls.
The paired matcher, preprocessing, I/O scheduler, Zstd state, entropy
coding and decoder remain in place. No production change, new user option,
desktop load, competitor timing or Silesia tuning. The research 659
adapter is separate. Preserve both baselines.

## What to change next

In 1346 the compact path took 311.308 ms for 11,567,951 sequences in the
control and 353.539 ms for 11,580,997 sequences in 164. The difference is
about 3.6 ns per sequence. The number of sequences grew only 0.11%.
Target the dependent loads and index updates at the next match boundary.
On captured prefixes, measure the fraction of long probes that can be
predicted before the preceding match ends. Compare the cost of a prediction
with the cost it actually avoids. Reject it if useful coverage is low.
Do not keep rearranging the same stores, or optimize the entropy writer
to explain this slowdown.

## 1329 and 1346 | Attribution

1329 traces original matcher calls including index and discarded work.
All counts, bytes, sequences and matched lengths reconcile with [1327](hprice-speed.md).
On easy data, the 15-bit long and 13-bit short tables with six-byte
short keys handled 430,554,274 input bytes. Of 11,567,951 sequences,
76.16% followed the previous match without literals. 71.21% were direct
offsets without literals. The main 17/13-bit, five-byte path had 75.59%
zero-literal sequences on easy and 29.39% on medium. The main medium
paired path had 21.53%. These profiles motivated a boundary-first parser.

1346 times the original entry and two alternatives, one warmup and six
rotated single-worker trials on easy. The full archive was restored
and compared on every run. Absolute totals include extra tracing and
a post-search sequence walk. The remainder includes those diagnostics,
metadata and hashing as well as entropy coding. Paired deltas are
medians of within-trial differences and need not add up.

| Mode | Whole traced ms | All search ms | Compact ms | Paired whole / search / remainder ms |
|---|---:|---:|---:|---:|
|0|774.551|426.701|311.308|0 / 0 / 0|
|164|823.965|474.543|353.539|+41.929 / +44.734 / −2.002|
|180|828.691|483.177|360.213|+50.218 / +55.658 / −5.440|

## Search experiments and rejection evidence

* 1330 screened 16 variants of orbit.hpp. Two widths share the
  existing Zstd tables. Independent search chooses between a recent
  distance, an eight-byte candidate and a shorter candidate. A second
  long probe can supersede the shorter hit. Mode 53 retains both
  positions at +1 and +2 and saved 73,194 bytes on easy. Omitting
  +2 was costly. Modes 40 and 42 grew by more than 1.4 MB.
* 1331 tested the direct zero-literal path in orbit-dense.hpp. Mode
  96 preserved 53's size. Removing +2 cost 370,010 bytes vs 96 in
  mode 98. These are single passes for size screening only.
* 1332 tested orbit-front.hpp. It masks unusable distances at entry,
  compares both candidates against safe addresses and uses a dedicated
  sequence store on a boundary hit. 164 uses the existing SIMD prefix
  length helper. 132 applies the same approach only to 15-bit tables.
  420 restricts 164 to the 17-bit path. The parser uses the pinned
  encoder's offset representation, hash functions and sequence interface.
* 1333 compared all four development archives. Savings of 164 vs 0
  were 72,608 / 21,252 / −6,481 / 0 bytes, net 87,379 bytes.
  132 saved 51,483 / 63 / 0 / 0. 1338 rebuilt the compact entry
  with clang-cl x86-64-v3 for both sides. In four rotated easy trials,
  164 lost all four with 728.658 vs 669.128 ms median encode time.
* 1339 tried conditional loads and publishing positions before match
  extension. Earlier updates also change the last few insertions of
  each block. A single pass suggested a 0.15% time gap in 181.
  1340 and 1341 contradicted that result. 1344 completed the size
  screen with the other sets. Savings of 180 were 72,627 / 21,279 /
  −6,481 / 0 bytes, net 87,425. 181 saved only 16,228 bytes overall.

## Whole archive timing

Memory input, 1,000 files per 610 MB development class. Encode includes
metadata and archive construction. Decode includes index reading and
copying all restored bytes. Equality and input reads are outside timing.
CPU 0 for one worker, normal OS placement for 20. One warmup, rotating
order. Each cell is median encode / decode in ms. The process peak field
includes input, archive, restore and previously allocated buffers. It is
not an isolated measurement of codec working memory.

| Run and class | Workers × rounds | 0 | 164 | 420 |
|---|---|---:|---:|---:|
|1334 easy|1 × 6|673.419 / 247.668|718.369 / 247.776|680.577 / 245.643|
|1334 medium|1 × 6|1341.845 / 563.856|1376.354 / 549.649|1379.915 / 572.718|
|1337 easy|20 × 9|91.260 / 79.447|91.675 / 79.419|87.406 / 78.200|
|1337 medium|20 × 9|182.210 / 105.808|187.724 / 104.311|185.910 / 105.094|

| Run on easy | Workers × rounds | 0 | 164 | 180 | 181 |
|---|---|---:|---:|---:|---:|
|1340|1 × 8|683.535 / 246.699|717.702 / 249.529|730.684 / 260.059|735.177 / 249.558|
|1341|20 × 12|88.944 / 77.479|93.624 / 80.735|93.278 / 77.482|92.092 / 77.526|

Mode 420 won 7 of 9 parallel easy compression trials but lost 5 of
6 single-worker easy and all 6 single-worker medium trials. All three
candidates in 1340 lost every single-worker encode trial to the control.

## Verification

1335 used 45 separate files (64,242,021 bytes). 164 reduced archive
size by 5,755 bytes and took 100.620 vs 95.876 ms to encode. 1345 used
another 36 files (81,450,514 bytes). 180 reduced the archive by 12,997
bytes but took 143.434 vs 141.520 ms. Six rotated trials each. Files
are selected by sorted path, extension, size band and exclusions from
earlier holdout hash manifests. Related libraries can share content.
Neither set is reserved as a future final validation set.

1336 / 1342 / 1343 run 164 / 180 / 181 on the same 6,000 generated
cases each with protected input boundaries, two table sizes, stale
indices, limited history, repeated and random bytes. Reconstruct each
sequence's distance with ZSTD_updateRep, check the match against input,
verify literal spans, both active distance slots and the terminal
literal count. Also compare complete decoded files on every archive run.
No claim of exhaustive input safety.

## Reproduction

Use the archived lab<ID>.cmd, driver binary and source snapshot in
AST Bench/research1075/ID. The scratch directory is AST Bench/Temp/research1075.
For 1329 and 1346 pass Baseline to orbit-trace and orbit-cost. For the
three guard runs use orbit-guard with the mode above (1336 default).
For the remaining runs invoke orbit-run with Baseline, worker count,
rounds, set mask and modes in the order in orbit-check.py. Mask 5
uses files<ID>.txt in place of Baseline, generated from hold<ID>.csv
after confirming hashes. Zero rounds denotes a single unranked pass.
Mode 0 in development size screens is compared byte for byte against
a separate DLL linked with untouched Release libraries. Run
py -B orbit-check.py results/<ID>.csv with all earlier results present.
