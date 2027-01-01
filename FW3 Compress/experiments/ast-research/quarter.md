# Private coding coverage, parallel literal streams and rANS

1493–1501, i7-12700H, local resident development data. Keep 659, the
1483 and 1489 candidates, the installed build and the frozen desktop
Silesia scores. No competitor retiming or remote use. The byte
accounting below describes the **1489 research codec**. A share of
encoded bytes measures neither ownership of source lines nor the
amount of compression caused by any one algorithm.

## 1499–1500. Where the bytes go

[quarter-share.cpp](quarter-share.cpp) runs 1489 over the four
610,000,000-byte sets. Restore every frame, compare against its input,
check every packed length against 1489 and account for every output
byte. External frame lengths and the archive UI are outside the test.
1499 measured Zstd literal sections as one category. 1500 separates
stored literals within them, validates sparse match distances and
lengths, and reconciles all 584 rows with 1499. This distinction matters.
39,390,873 bytes in the hard class alone were stored in ordinary
literal sections. Counting them as coded would bias the comparison.

|Set|Direct bytes|AST coded|Zstd format coded|Framing|AST / coded|AST / output|
|---|---:|---:|---:|---:|---:|---:|
|Easy|73,348|9,836,725|41,358,780|18,997|19.21%|19.18%|
|Medium|7,173,000|146,882,460|77,300,272|25,157|65.52%|63.48%|
|Hard|590,920,581|2,373,156|1,552,729|5,520|60.45%|0.40%|
|Random|610,000,000|0|0|1,898|undefined|0%|
|Total|1,208,166,929|159,092,341|120,211,781|51,572|56.96%|10.70%|

* Private coded bytes are 156,682,577 bytes of 320-symbol sections
  including local tables and jumps, 36,608 dictionary bytes and
  2,373,156 bytes of sparse references. The last represent 13,864,852
  match bytes. No direct data is credited to either codec.
* Direct bytes include raw blocks, sparse gaps and uncoded literals
  of both formats. Framing includes the wrapper, digest, maps, count
  of sparse records, frame and block headers and raw literal headers.
  The coded categories include their own local coding information.
* Standard-coded bytes include sequence sections (117,720,160),
  coded literal sections and RLE. AST's routing, matches and reversible
  transforms also affect this output. A shared format does not identify
  who computed the matches. The entropy methods themselves build on
  established techniques. The denominator for AST / coded is the
  sum of the two coded columns, 279,304,122 bytes. The random class
  has no coded bytes. Its 146 sparse frames contain no references.
* The 286 tag-218 frames include 8,730 wide sections, 161 stored.
  The remaining 8,569 code 191,883,306 post-transform literal bytes,
  including 21,674,344 pair symbols. The other 298 frames use 139
  (270) or 175 (28). A tag alone does not identify the coded share.
* Repack and verify every existing length table. Splitting each table
  into groups of 8, 16, 32 or 64 symbols with one sparse/dense bit
  per group saves at most 18,701 / 25,334 / 28,947 / 26,983 bytes
  respectively under an exact bit count with fallback to existing
  tables. This is a screen with no implementation speed claim.
  Current tables take 898,710 bytes. Larger opportunities are in
  commands, which alone take 39,967,926 of 51,287,850 easy bytes.
  See [earlier command experiments](budget.md) before attempting
  another design.

## 1493–1495. Decode whole medium frames

One warmup, four single-worker passes pinned to CPU 0, six 20-worker
passes, rotate eight methods by three each time. Medians in ms
include the queue. Each study verifies 14,016 queue restores and
rejects 1,168 altered checksums. Compare within a study because
different streams were measured separately.

|Mode|1493 one|1493 twenty|1494 one|1494 twenty|
|---|---:|---:|---:|---:|
|0|522.950|62.572|544.159|61.756|
|1|520.097|62.782|531.534|63.209|
|2|519.609|62.733|528.396|62.726|
|3|517.071|61.479|517.964|62.007|
|4|513.012|62.413|540.466|62.393|
|5|511.821|62.814|520.074|63.802|
|6|511.949|62.842|514.592|61.904|
|7|511.750|62.365|520.071|61.584|

1493 holds 218 output fixed at 231,380,889 bytes and varies the
expansion buffer in one DLL, even shared, odd dedicated. Four or
five rounds per reload (bit 1), serial or packed prefix output offsets
(bit 2). No consistent benefit from separating buffers. Mode 6
reduces paired time by 2.16% and 0.78% vs 0, with 4/4 and 5/6 wins.
The parallel ratio median differs from the ratio of wall medians.

1494 uses private tag 219. Give each lane one contiguous output
interval bounded by floor(j*n/4), preventing pairs across cuts.
The reader can write independently and check the exact interval end.
[quarter-read.inc](quarter-read.inc) checks either one group or four
at a time (bit 2). Use four or five rounds (bit 0), serial or packed
fields (bit 1). Mode 6 reduces paired single time by 6.11% vs 0.
Parallel time changes by +0.06% with three wins. Size increases
1,117 bytes vs 218. No evidence to adopt 219. 1495 tests exactly
sized output against protected pages with all eight readers.
29,120 restores, 1,501 coded inputs, 24,654 required rejections
including 13,509 truncations, and 3,640 short writes.

## 1496–1498 and 1501. Replacing the prefix code

[ans-screen.cpp](ans-screen.cpp) reconstructs each 1489 dictionary
from the committed literals and replays every 218 section byte for
byte. For each alternative encode and decode all 8,730 sections and
compare with the plaintext. One warmup and two timed passes on CPU 0,
rotating order per section. 209,520 and 340,470 section comparisons.
The totals below replace just the measured sections in the frame
accounting. Include model, state, refill words and the same dictionary,
commands and headers. Only 218 and 219 have full frame implementations.
rANS has a fixed configuration per screen, no dynamic selector.
These are section timings in ms, excluding training and other stages.

[residual-ans.hpp](residual-ans.hpp) uses a normalized distribution
of 320 symbols. Encode cumulative counts with 104 unary high bytes
and 40*(log-9) low bytes. Add nine header bytes, four bytes per state
and shared 16-bit refill words. The reverse writer replaces division
with an integer reciprocal. For f greater than one the shift is
32+floor(log2(f-1)). Rounding the reciprocal upward introduces less
than 1/f error for a numerator below 2^31. For frequency one compensate
for the high product being one low. A direct division writer provides
an independent check. Reject malformed distributions, missing refills,
unexpected final states and incorrect expansion lengths.

|1497 mode|Easy total|Medium total|Medium encode passes|Medium decode passes|
|---|---:|---:|---:|---:|
|0, 218|51,287,850|231,380,889|203.58 / 199.58|151.79 / 152.01|
|1, 218 packed 5|51,287,850|231,380,889|195.46 / 196.29|139.28 / 139.58|
|2, 219 packed 4|51,288,403|231,382,006|193.50 / 192.63|147.85 / 148.36|
|4, log 11 scalar|51,501,404|231,226,889|636.95 / 637.16|826.37 / 826.74|
|8, log 10 fast|51,411,486|231,403,933|315.56 / 315.91|473.86 / 473.88|
|9, log 11 fast|51,501,404|231,226,889|314.74 / 312.93|506.68 / 506.71|
|10, log 12 fast|51,604,360|231,348,744|313.61 / 315.96|518.78 / 517.60|
|11, log 13 fast|51,710,947|231,556,030|311.36 / 309.41|524.00 / 524.99|
|12, log 11 fast 8 states|51,533,418|231,298,000|308.89 / 309.09|679.58 / 680.41|

1496 runs modes 0–7. Modes 3–7 are scalar controls for 8–12 in
1497, four states except the last. Speculate the next word store,
advance conditionally, and batch independent refills when all reads
and two-byte writes fit. Log 11 cuts scalar times substantially but
still loses to 218. It saves 154,000 bytes on medium and adds 213,554
on easy. Keep the negative result. No format promotion.

1498 runs [ans-guard.cpp](ans-guard.cpp) with protected pages and
compares exact output against direct division. 261,035 quotient
checks, 3,840 restores, 526 coded cases, 12,722 required failures
and 1,920 insufficient capacities. 1501 repeats this test after
limiting the unroll pragmas to supporting compilers. Identical counts.
This is a research check, not exhaustive corruption testing.

## Reproduction

Use the [1489 layout and dependencies](yield.md). Snapshots under
FW3 Data/FW3 Compress/AST Bench/research1075 include lab<ID>.cmd,
the drivers, adapter binaries and result CSV. Use matching snapshots
for headers. For 1493 and 1494 build adapters with br<ID>.cmd as
in 1489. Save standard output in results/<ID>.csv.

* Run decode1493 with Baseline, duo1483.dll and duo1493.dll.
  Run decode1494 with Baseline and duo1494.dll twice as both DLLs.
* Run check1495, check1498 and check1501 without arguments.
* For 1496, 1497, 1499 and 1500 run rank<ID> with Baseline and
  duo1489.dll, keeping budget-reader.dll next to it.
* Run `py -B quarter-check.py results/<ID>.csv` with the other
  CSVs present, including 1489. Use the current checker for 1499.
