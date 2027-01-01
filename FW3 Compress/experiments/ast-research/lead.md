# Match boundaries and relative distances, 1347–1371

Build on [the 164 parser](orbit.md) using local i7-12700H memory
archives. Only the C++ research overrides change. No new format, user
setting, installation, desktop job, Silesia trial or competitor timing.
Mode numbers below are local to the Orbit driver. 0 uses the Release
1064 search and 164 is the independent dual-index reference. The older
659 lzbench adapter is unrelated to these numbers.

## 1347 | What can be predicted before counting a match?

A probe is a pass through the main search loop. A hot match here is
a full eight-byte direct hit exactly at the previous boundary with no
higher-priority repeat selected. Exclude immediate repeats from pairs.
Try the previous lengths before updating each predictor. Clear history
at every block. Attempts require a nonzero estimate and room to probe
the predicted boundary. Heads of adjacent hot pairs are a potential
target. Even a correct forecast may address a slot changed by subsequent
index updates. No forecast is accepted as evidence of a match.

Easy 15-bit path, 24,431,320 probes, 11,006,736 successful main searches,
7,210,089 hot hits and 5,133,142 immediate hot-to-hot transitions.

| Predictor | Attempts | Exact lengths | Exact and followed by another hot hit | Share of successful searches |
|---|---:|---:|---:|---:|
|Fixed 8|7,209,479|679,411|430,523|3.91%|
|Previous hot length|7,202,198|341,240|168,278|1.53%|
|Previous length in 1,024 wide-hash buckets|5,681,689|2,049,207|1,511,805|13.74%|
|Previous length by first byte|6,946,582|1,482,159|1,066,201|9.69%|

The wide-hash estimate got 36.07% of attempted lengths right but covered
only 29.45% of pairs. On medium 17-bit data, exact lengths followed by
another hot hit covered 1.80% of successful searches. No timed results
from this instrumented run. kind 0 stores the sixteen predictors in
lead-stats.hpp order. kind 1 stores length counts with 64 or more pooled.

## Experiments

* 1348–1349. Modes 545 and 546 use a 1,024-entry length predictor to
  prefetch a wide slot or the candidate data. 547 uses the first byte,
  548 uses 8,192 buckets. 549 assumes eight bytes. 550 and 551 prefetch
  candidate data or the slot immediately after the true length is known.
  The predictions only warm memory. On six rotated easy trials 546
  took 686.724 ms vs 669.000 for 164. The cheapest fixed hint took
  674.496 ms. Reject the extra traffic and table initialization.
* 1350 and 1352. Fuse consecutive boundary hits without writing anything
  on a failed probe. Test scalar and SIMD counts, with entry after
  full hits or after all normal matches. 553 took 676.290 vs 660.910 ms
  in six trials. About 71% adjacent hot hits did not pay for the checks
  and fallback. The same position can be inspected again after a miss.
* 1351–1352. Inspection of the x64 object showed two range comparisons
  per position and multiple stores for a zero-literal command. Test
  one 64-bit store, unsigned interval checks and a direct nonzero
  first-set-bit operation separately and in combination. 563 (the
  first two) cut paired time only 0.91% vs 164.
* 1353–1355. Instead of checking both ends of the interval and later
  subtracting the selected index, compute the backwards distance first.
  For position p and floor L, d = uint32(p − slot) is admissible when
  0 < d < p − L. A future slot wraps outside the range. Invalid slots
  become zero, giving a readable address at p but no valid match. Use
  the distance directly when the bytes compare equal. 570 uses this
  for the 15-bit table and leaves the 17-bit path at 164. 571 adds the
  packed command store. 572–575 also defer loading the second word and
  use the direct bit scan, so those two effects are coupled.
* 1360–1362. 1570–1575 test compact literal writes up to eight bytes
  with a cold fallback, conditional selection of repeat distances and
  the compact zero-literal store. The fast literal copy uses the pinned
  arena's slack and only runs with at least nine input bytes remaining
  at the probe. Single-worker results did not beat 570 consistently.
* 1366. Size check on the other three development archives. Together
  with easy, 570 saves 72,608 / 21,252 / −6,481 / 0 bytes vs 0,
  87,379 bytes total. These gains come from the original 164 parser.
  The new work preserves all of its encoded bytes in the serial tests.
* 1367. A separate 36-file archive, 66,580,032 bytes, excluding earlier
  holdout hashes. Size 12,496,446 vs 12,503,554 bytes in 0. Median
  encode 86.491 vs 88.822 ms for 164 (six wins) and 85.939 ms for 0
  (two wins). This is a generalization check, not a final holdout.

## Whole archive results

Each development class has 610 MB in 1,000 files. One warmup then
rotated trials with one worker pinned or 20 normally scheduled workers.
Times in ms include archive construction or reading and restoring to
memory. Comparison happens after timing. The process peak includes
shared data and verification buffers, so it cannot isolate codec memory.

| Easy, workers × trials | 0 encode | 164 encode | 570 encode | 570 wins vs 164 | 570 decode |
|---|---:|---:|---:|---:|---:|
|1354, 1 × 8|621.537|661.373|639.886|8/8|229.799|
|1355, 20 × 12|82.746|86.431|84.291|10/12|75.547|
|1361, 1 × 6|621.474|665.228|636.676|6/6|230.066|
|1362, 20 × 12|83.881|88.835|88.987|5/12|75.424|

The parallel improvement did not reproduce reliably. Single-worker
compression still trails 0. No promotion. In 1368, six rotated trials
with tracing, the 15-bit matcher took 290.810 / 323.104 / 304.498 ms
for 0 / 164 / 570. That is 5.758% less time than 164 and 57.614%
of the previous gap closed on this path. Other traced work was
313.263 / 311.639 / 313.638 ms. The instrumentation changes absolute
times. All sequence counts and matched bytes agree between 164 and 570.

## 1369–1371 | Wider index

2618 applies the 570 change to both widths. On easy the 15-bit table
does most of the work. On medium it handles only about 0.3 MB, while
the 17-bit table handles about 25.6 MB. The remaining paired route
is untouched. Four single-worker and eight parallel rotated rounds.
The final sweep overlapped some local result validation. Treat
small differences in these timings as inconclusive.

| Set and workers | 0 encode | 164 encode | 570 encode | 2618 encode |
|---|---:|---:|---:|---:|
|Easy 1|628.978|660.603|637.850|638.197|
|Medium 1|1243.047|1269.471|1255.993|1267.467|
|Easy 20|90.636|94.041|93.008|92.086|
|Medium 20|187.822|185.084|180.779|183.884|

570 won all 18 single-worker easy trials against 164 across 1354,
1361 and 1369, and only one against 0. The wider change did not
give a consistent additional gain. Preserve 570 as the independent
candidate, leaving 1064 and the 659 adapter untouched. The next
target is the 15-bit path's remaining 13.688 ms gap in 1368. Examine
which short-index probes can be pruned without changing sequence
selection, including the cost of correcting mispredictions.

## Checks and reproduction

All runs restore every file and compare its contents. The first 1355
attempt stopped during warmup with a generic integrity error when the
harness required a byte-identical parallel archive. Retain that partial
attempt separately. io::collect allows completion-dependent physical
offsets. The revised comparison checks equal archive size, header up to
the index hash, encoded metadata, record sizes, digests and every record
payload by logical ID. Each archive independently passes Tree::read's
index check. Between 776 and 1,041 of 1,065 offsets moved across the
38 comparisons in repeated 1355. Single-worker equality remains strict.
The original warmup failure did not identify the exact assertion, so
only the instrumented rerun establishes the source of its byte differences.
In all checks requiring identical encoding the reference is 164.
Mode 0 has its own distinct output and is always round-trip checked.

1356–1359, 1363–1365 and 1371 use guarded memory and the 6,000 cases
from 1336 per mode. Also compare both complete search tables, offsets,
sequence commands, long-length metadata, literal bytes and trailing
count to 164 before validating distances against the input. This
does not establish safety for arbitrary untrusted archives.

Use AST Bench/Temp/research1075 for scratch. AST Bench/research1075/ID
contains source snapshots, labID.cmd, the binaries and results. Build
with the recorded MSVC x64 environment and 1064 static libraries.
Run orbit-leads with Baseline 1 0 1234 164 for 1347. For ordinary runs
use orbit-run with Baseline followed by the width, rounds, mask and
modes in lead-check.py. Zero rounds is a size screen only. For 1367
replace Baseline with files1367.txt after checking hold1367.csv.
Capture stderr in moved<ID>.log for width 20. For orbit-guard use modes
570, 571, 546, 553, 1570, 1573, 1574, 2618 respectively. For 1368 run
orbit-cost with Baseline. Validate with py -B lead-check.py results/ID.csv
in the research tree with prior CSVs present.
