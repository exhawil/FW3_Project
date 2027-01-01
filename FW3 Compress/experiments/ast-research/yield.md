# Residual training inside the output buffer

Experiments 1477–1492. Local i7-12700H, resident inputs, original
659 reference and [1475](wide-scan.md) control. No Silesia tuning,
competitor timing, remote sessions, release edits or installation.
These experiments keep the existing match parser, sequence coding,
outer transforms, frame checksum and the 1475 input policy. Only
private research tag 218 permits new sections. Whole-frame sizes
include dictionary, jumps, command stream and all headers. Frame
boundaries are external. Section screens below are separate.

## 1477–1478. Mixed literal sections

[yield-map.cpp](yield-map.cpp) aligns both compressed streams by
outer block index. Compare both outputs against the source frame.
There are 5,205 easy and 6,287 medium blocks. One medium block is
compressed in 659 but stored in 1475. Its entire block size matters.
Every pair of compressed blocks has identical command bytes.
Observed savings vs 659 including differences in outer fallback
but excluding 128 dictionary bytes per frame:

|Minimum literal bytes|Easy blocks|Easy saved|Medium blocks|Medium saved|
|---|---:|---:|---:|---:|
|All|5205|103,146|6287|3,991,790|
|1024|3564|123,045|6158|3,989,905|
|2048|2676|128,982|6061|3,991,265|
|4096|1371|112,134|5825|3,991,272|
|8192|421|57,416|5299|3,967,364|
|16384|25|3,745|4347|3,827,547|

A 2 KiB cutoff is attractive. The screen above cannot price entropy
table reuse or outer decisions after switching, so test real streams.
In [wide-hybrid.h](wide-hybrid.h), stock raw headers with low nibble
12 use three bytes and at most 131,072 literals. Bit 23 cannot be
set. Reserve it only in tag 218. Bit 22 selects uncompressed wide
literals, bits 4–21 carry their original length. No new byte per
block. Disable Huffman table repetition after wide output. Smaller
sections go through the original literal writer and reader. If no
wide section is used, leave the original frame and omit the trailer.

1478 alternates 1475 and eight writers by frame, one pass on CPU 0.
Use 1, 2, 4 or 8 KiB cutoffs with either the 1475 model (modes 0–3)
or all bytes of the first eligible literal block (4–7). Check all
2,628 restores. At 2 KiB, raw sampling yields 51,445,789 and
232,722,400 bytes. First-block training gives 51,429,650 and
233,300,802. The first residual block is insufficient on medium.
Do not make a permanent frame decision on that block's histogram.

## 1479. Model screening

[yield-rank.cpp](yield-rank.cpp) extracts stored literal sections
of at least 2 KiB from 1475. Test 18 models, check 157,248 section
restores and reproduce the original 128-byte dictionary and every
qualifying literal section exactly for mode 0. Sizes include the same
dictionary budget. No outer fallback or command changes in this test.

|Model|Easy byte change|Medium byte change|
|---|---:|---:|
|0, 128 source windows, original integer score|0|0|
|1, fractional log score|+1,930|−96,074|
|5, fractional log with an 11-bit cap|+2,610|−108,695|
|8, count only|+50,104|+457,701|
|11, only 16 source windows|+23,397|+480,047|
|12, full residual history, original score|−194,560|−1,389,237|
|13, full residual history, fractional|−208,039|−1,465,106|
|14, full residual history, approximate entropy change|−176,766|−1,158,853|
|17, 64 source windows plus first residual|−16,320|−262,676|

Other trials include modifying the penalty and reducing the sample.
See [the score functions](yield-model.hpp) and [results](results/1479.csv).
The fractional logarithm linearly interpolates adjacent powers of two.
Full residual mode 13 reduces all 140 eligible easy and 146 medium
frames. Its 160.33 ms of training on medium, vs 29.84 ms for the
original, is prohibitive. Use the same idea with bounded sampling.

## 1480–1483. Delayed coding

[yield-compact.hpp](yield-compact.hpp) stages eligible literal runs
as raw sections in the actual frame output. Let the original engine
finish its command stream and outer raw-block decisions. Inspect
only committed sections for training. After the model is fixed, walk
forward, rewrite literals and move subsequent command bytes down.
The write cursor never passes unread data. Each section has a raw
fallback of exactly its reserved size. The coded writer consumes
all input before writing and raw copies use memmove. No second
match pass or second frame buffer. An outer raw block can miss a
later opportunity because the provisional size was too large.

1480 and 1481 each verify 2,628 restores on easy and medium. Rotate
by frame on CPU 0. Times here are single sums for screening only.
1480 tests full residual training with rules 0, 1 and 5, midpoints
of 512 through 4096 bytes and two sampling windows. In 1481 rule 5
is fixed. It ranks pairs by count times the sum of capped single
prices minus the pair price and one bit. A pair cannot be more
frequent than either component, so its gain is bounded by 10 bits
per occurrence. Skip groups of eight histogram entries when none
can beat the current 64th score, retaining ascending key order.

|1481 mode|Sampling per eligible block|Easy bytes|Medium bytes|Medium encode ms|
|---|---|---:|---:|---:|
|0|All literals|51,242,945|231,272,381|1550.77|
|1|Center 512|51,307,845|231,960,352|1424.52|
|2|Center 1024|51,282,416|231,734,547|1422.07|
|3|Center 2048|51,263,225|231,582,874|1429.42|
|4|8 windows, 512 total|51,292,312|231,761,216|1426.17|
|5|8 windows, 1024 total|51,272,450|231,599,615|1423.27|
|6|8 windows, 2048 total|51,260,022|231,509,922|1431.67|
|7|8 windows, adaptive|51,287,850|231,380,889|1435.18|
|8|1475|51,476,423|232,726,020|1500.94|

Fix mode 7. Each window has floor(clamp(n/16,512,4096)/8) bytes
for literal length n. The eight windows are equally spaced. Medium
keeps 92.54% of the gain of full training over 1475. 1482 checks
18,200 protected-buffer round trips, 20,404 malformed or truncated
sections and 3,640 insufficient-capacity writes.

## Whole-frame comparisons

1483 rotates 659, 1475, 1483. 1489 rotates 659, 1483, 1489 and
also requires identical 1483 and 1489 output bytes. One warmup,
three single-worker and six 20-worker trials. Reuse the original
610,000,000 bytes per class. Each experiment verifies 19,272 restores
against input outside the timed interval. Wall times include the
worker queue. The tables give medians in ms, encode / decode.
Time changes quoted in the text use the median of paired trial ratios.

|Set|659 bytes|1475 bytes|1483 and 1489 bytes|
|---|---:|---:|---:|
|Easy|51,560,881|51,476,423|51,287,850|
|Medium|236,699,122|232,726,020|231,380,889|
|Hard|594,851,986|594,851,986|594,851,986|
|Random|610,001,898|610,001,898|610,001,898|
|Total|1,493,113,887|1,489,056,327|1,487,522,623|

|1483 class / workers|659|1475|1483|
|---|---:|---:|---:|
|Easy 1|544.351 / 217.185|590.395 / 222.566|575.316 / 220.363|
|Easy 20|59.135 / 35.661|64.719 / 35.351|62.314 / 35.250|
|Medium 1|1301.535 / 486.148|1503.295 / 518.027|1439.381 / 514.680|
|Medium 20|162.445 / 59.739|187.729 / 63.952|179.367 / 62.769|
|Hard 1|145.827 / 68.975|152.184 / 73.827|159.497 / 70.601|
|Hard 20|43.888 / 41.505|43.654 / 41.499|43.231 / 41.501|
|Random 1|72.472 / 39.506|72.601 / 40.894|66.545 / 40.515|
|Random 20|28.444 / 28.515|28.457 / 28.457|28.458 / 28.390|

1483 shrinks 144/146 easy and all medium frames vs 1475. On medium,
encoding takes 4.25% and 4.66% less time in all three and six pairs.
Decoding takes 0.63% and 1.53% less time with 3/3 and 5/6 wins.
Against 659, medium still costs 10.59% / 11.26% more time to encode
and 5.87% / 5.07% more to decode.

## Independent files, guarded boundaries and bypass

1484 uses 72 new files selected after freezing the writer, excluding
prior manifest hashes. Check 76 frames and 1,596 restores. Sizes for
659 / 1475 / 1483 and counts vs the previous writer:

|Type|659|1475|1483|Smaller / larger vs 1475|
|---|---:|---:|---:|---:|
|DLL|3,736,515|3,652,886|3,629,737|12 / 0|
|EXE|6,540,142|6,406,838|6,396,367|11 / 1|
|Header|589,198|591,569|589,668|12 / 0|
|JPEG|12,625,731|12,625,731|12,625,731|0 / 0|
|LIB|1,125,142|1,123,822|1,117,727|10 / 2|
|TTF|12,334,454|12,321,555|12,285,937|11 / 1|
|Total|36,951,182|36,722,401|36,645,167|56 / 4|

One warmup and six rotations per frame on CPU 0. Summed frame
medians in ms are 140.593 / 48.091, 171.240 / 51.588 and
156.371 / 50.903. Nine headers still grow vs 659. 1492 explicitly
replays this same panel and checks byte identity between 1483 and
1489. That replay is not new independent evidence. Its times are
137.681 / 47.117, 154.835 / 49.534 and 152.942 / 50.843.

1485 and 1490 use eight synthetic families and 18 sizes, checking
both directions between the dynamic and fixed builds. Each has
144 identical outputs, 288 restores and 380 rejection checks.
Five inputs contain both standard and wide sections. Test all
lengths 0 through 131072 for header separation. The first 1485
driver wrongly excluded existing method 1 below 4096 bytes.
Correct the expectation and rerun. This does not certify the
experimental format for arbitrary hostile data.

Single-worker hard encode in 1483 takes 4.89% longer than 1475.
1486 isolates the bypass by alternating both binaries with their
own selection disabled or enabled, one warmup and eight rotations
per frame. All 10,512 restores pass, outputs match exactly. No hard
or random frame triggers the wide policy. For the 124 flat hard
frames the paired change between enabled binaries is +0.25% and
for the 22 others −0.47%. Enabling the policy inside 1483 costs
+0.53% and −0.05%. The earlier 4.89% did not reproduce under this
hot-frame protocol. Its source is unresolved.

## 1487–1492. Time and memory

1487 instruments 1483 and checks its bytes against the unmodified
binary, one warmup and three timed passes, 1,168 restores with 659.
Single-worker medium medians in ms are 1444.952 / 496.421. Staging
takes 5.636 and compaction 261.648. The latter includes training
19.410, scan 124.158, tree 28.163 and emission 81.714. Literal reads
cost 150.854 including table setup 17.508 and expansion 132.856.
6,055 sections contain 184,108,410 literals. Avoid another large
effort on staging before addressing scan, emission or expansion.

1488 and 1491 run one process per codec and worker count. Touch the
610 MB input and reusable worker buffers before loading the DLL,
then process and verify all 146 frames. Each cell shows process
peak working set / growth over pre-load peak, MiB. Growth includes
threads, adapter, contexts and code pages. These peaks are distinct
from the three-engine timing harness and are single observations.

|Build|1 worker|20 workers|
|---|---:|---:|
|659|601.684 / 5.910|866.500 / 109.211|
|1475|606.180 / 10.387|898.273 / 140.980|
|1483|606.980 / 11.184|905.453 / 148.164|
|1489|603.172 / 7.387|877.000 / 119.703|

[1489](yield-lean.inc) shares one aligned per-thread scratch area
between the histogram, encoder and decoder expansion. Their lifetimes
are disjoint because the adapter is synchronous. Only fixed 218 and
ordinary baseline output are needed in this build. 20-worker peak
falls by 28.453 MiB vs 1483. The corresponding peak process commit
falls from 907.320 to 879.434 MiB.

|1489 class / workers|659|1483|1489|
|---|---:|---:|---:|
|Easy 1|537.097 / 212.750|554.664 / 218.425|557.030 / 218.576|
|Easy 20|59.424 / 35.248|65.535 / 35.351|62.530 / 35.303|
|Medium 1|1305.780 / 485.411|1449.675 / 509.040|1435.141 / 524.711|
|Medium 20|161.619 / 60.057|182.828 / 62.813|174.820 / 66.276|
|Hard 1|157.361 / 69.071|163.531 / 71.726|152.964 / 72.424|
|Hard 20|44.951 / 41.253|45.135 / 41.147|43.382 / 41.341|
|Random 1|72.969 / 41.973|71.511 / 40.951|72.752 / 40.926|
|Random 20|28.761 / 28.649|28.489 / 28.514|28.436 / 28.656|

1489 cuts medium encode time 1.03% and 2.85% vs 1483 but decode
takes 2.30% and 5.51% longer, losing all pairs. Keep both. Next
separate the decoder buffer address and the code specialization
effects while retaining the two encoder phases in shared storage.
No promotion or change to the frozen success criteria.

## Reproduction

Use [the same pinned dependencies and scratch layout](wide.md).
Numbered snapshots are under FW3 Data/FW3 Compress/AST Bench/
research1075. Each lab<ID>.cmd builds its driver. Use br<ID>.cmd
for a numbered adapter after creating its duo<ID> scratch directory
with codecs.h. Copy the resulting duo.dll to duo<ID>.dll. Commands
refer to local paths. Use matching snapshot sources, including the
headers, if the working tree has advanced. Keep the results together.

* 1477 runs ym1477 with Baseline, next659.dll and duo1475.dll.
  1478, 1480 and 1481 run heat<ID> with Baseline, duo1475.dll and
  duo<ID>.dll. 1479 runs rank1479 with Baseline and duo1475.dll.
  The inventory and rank drivers require budget-reader.dll.
* 1482 runs check1482 without arguments. 1483 and 1489 run batch<ID>
  with Baseline, next659.dll, duo<control>.dll, duo<ID>.dll, 4, 4,
  ID. Controls are 1475 and 1483 respectively. Save ID.raw. As in
  1472, prefix data with a numeric set column in group order and
  retain one header. Supply the raw path as the second argument to
  the CSV verifier to check every normalized row.
* 1484 uses hold1484 with next659.dll, duo1475.dll, duo1483.dll and
  verified paths from hold1484.csv in order. The selection script
  is wide-hold.ps1. 1492 uses equal1492 with next659.dll, duo1483.dll,
  duo1489.dll and exactly those same paths. Check the manifest
  against earlier hashes only, excluding the intentional replay.
* 1485 and 1490 use yb<ID> with duo1481.dll, the fixed DLL (1483
  or 1489) and 7. 1486 uses yield-bypass with Baseline, duo1475.dll
  and duo1483.dll. 1487 uses share1487 with Baseline, next659.dll,
  duo1483.dll and duo1487.dll.
* 1488 uses yield-memory and 1491 uses lean-memory. Pass Baseline,
  the DLL, numeric ID and workers. Collect the 1488 rows for 659,
  1475 and 1483 in that order for 1 then 20 workers. 1491 uses 1489
  only. Use the same CSV header as results/1488.csv.
* Run `py -B yield-check.py results/<ID>.csv` for each. For 1483
  and 1489 append the archived raw path. No input file names or
  class numbers participate in the encoder decisions.
