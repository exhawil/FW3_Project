# Finding repeated regions after long literal runs, 1393–1414

Local x64 i7-12700H, development data only. No Silesia tuning, desktop
load, competitor reruns, release changes or new archive format. Two
different harnesses. Experiments 1393–1413 use the 1064 archive path.
1414 uses the 659 research adapter. Never combine their totals.

## 1393 and 1411 | Lost intervals

The [previous byte ledger](short.md) localized a 6,509-byte regression
to one hard frame. Trace the 17-bit compact entry point on all sets.
Capture input, intervals and distances in the control. Replay the
candidate independently on the same bytes. Decode repcodes and verify
each match against the input. Compare the two unions of intervals.
For each whole lost match, check whether any candidate probe started
there with room for four matching bytes. This is a diagnostic of probe
coverage. A later slot position by itself does not prove an eviction.

The first 1393 trace incorrectly required all repeat sources to be
inside the end-of-block hash window. A valid initial repeat was
501,708 bytes back inside a 524,288-byte window. Check actual prefix
and allowed distance at the match position instead. The first 1411
trace stopped on differing block boundaries. Join on the concatenated
input stream, require byte equality throughout and count each original
start once. The hard route changes from 112 to 169 calls on exactly
2,079,033 bytes. Lost intervals crossing new boundaries are split.

| Hard 17-bit search | 570 | 16503 |
|---|---:|---:|
|Probe visits|416,655|475,600|
|Bytes matched by 1064|283,581|283,581|
|1064 match bytes absent|8,494|816|
|Of these, whole losses without a probe|6,912|357|
|Match bytes added vs 1064|569|3,125|
|Candidate match bytes|275,656|285,890|

In the worst 128 KiB block alone 570 missed 7,697 bytes, including
6,895 with no probe. None of the hard losses in 1393 started before
the stricter block floor. The large difference came from traversal.
The 15-bit search and the paired production route were left unchanged
relative to 570. The instrumented timings are not performance results.

traceID.csv has no header. Columns are set, call, origin, floor, length,
old and new sequence counts, old and new matched bytes, lost, gained,
probes, then nine lost-byte groups. In order these are partial, tail,
unvisited, exact slot, external source with newer slot, external other,
local newer, local other and unresolved four-byte hit. Last columns
count losses at distances over 8 KiB, over 128 KiB, at most 64 bytes
and before the end-of-block floor. Groups describe observations, not
mutually independent causal mechanisms.

## 1394–1402 | Which position to visit?

After L literals, 570 advances 1 + floor(L / 256). First vary caps,
logarithmic or periodic schedules, content jitter and short bursts
when local words suggest structure. Modes 16416–16447 use the low
five bits in orbit-front.hpp. See 1394–1396 for size screens. A cap
of 4 recovers 11,149 bytes on hard but does 33,043 visits on random
128 KiB blocks vs 1,747 before. Fixed strides can completely miss
copies at incompatible offsets. The logarithmic policy 16427 gives
the smallest four-archive sum among the finalists, with 100,366 bytes
saved vs 1064. It still misses many synthetic copies.

16480–16511 use gap-anchor.hpp after 4 KiB without a match. 16482
picks the first qualifying adjacent-byte signature. 16503 partitions
the remaining gap relative to the last match and selects one position
in each new group of 32. Score each byte as its XOR with twice the
next byte, then XOR with 0x57, truncated to eight bits. SSE2 takes
the unsigned minimum across both vectors, then the first tie. The
extra byte and tail are bounded. The score only proposes a position.
Normal byte comparisons decide every hit. No persistent model, new
wire data, additional table or user setting. 16631 limits 16503 to
17-bit calls and keeps the release 15-bit parser.

Synthetic 128 KiB blocks contain random prefixes and suffixes with
4–32 KiB structured spans. Each set has 96 pure random controls and
96 examples each of periodic data, records with random fields, records
with zero tails, 256-byte copies and variable-distance copies. 1397
omits the last family. 1398 and 1399 compare exactly the same seed.
1409 changes seed after selecting three candidates. All commands were
checked against their input. A miss means no matched byte inside the
span. These are parser tests, not archive ratios or speed measurements.

| Mode | Complete misses / 480, development | Fresh misses / 480 | Fresh random visits per block | Fresh total visits |
|---|---:|---:|---:|---:|
|570|204|201|1,747|2,385,867|
|16427|116|129|17,293|11,840,926|
|16482|0|0|13,191|9,675,925|
|16503|0|0|4,834|5,460,630|

16503 covers 49.48% of the fresh variable-copy spans vs 4.98% in 570.
About half the bytes are fresh random data in this family. Coverage
costs extra visits. Under these conditions 16503 uses fewer than half
the probes of 16427 across all families, over twice as many as 570.

## 1402–1413 | Whole in-memory archives

| Class | 1064 bytes | 570 bytes | 16503 bytes | Saved vs 1064 |
|---|---:|---:|---:|---:|
|Easy|52,647,496|52,574,888|52,574,888|72,608|
|Medium|267,257,680|267,236,428|267,236,200|21,480|
|Hard|598,918,566|598,925,047|598,914,562|4,004|
|Random|610,072,001|610,072,001|610,072,001|0|

Net 98,092 bytes saved, including 10,713 added by 16503. In the
[ledger](results/ledger1412.csv) the original problem frame changes
from 775,656 in 1064 to 782,165 in 570 and 771,718 in 16503.
The hard saving vs 570 comprises 8,192 fewer raw bytes, 4,149 fewer
literal-section bytes, 1,685 more sequence bytes and 171 more header
bytes. The full ledger reconciles all 3,214 Zstd frames. 1413 traces
16427 separately. It gets the same problem frame to 771,568 bytes.

Whole archive median encode / restore in ms, one warmup, rotate order,
one pinned worker or 20 OS-scheduled workers. Decode includes output
copies. Compare every restored byte outside timing. The memory peak
column includes previous allocations and the harness.

| Class, workers × rounds | 1064 | 570 | 16503 | 16631 |
|---|---:|---:|---:|---:|
|Easy 1 × 4|700.980 / 257.181|699.452 / 252.920|708.362 / 251.907|698.989 / 262.403|
|Medium 1 × 4|1373.893 / 563.529|1370.320 / 573.230|1374.409 / 590.686|1352.719 / 565.340|
|Hard 1 × 12|173.302 / 107.649|171.320 / 105.241|168.912 / 109.422|172.731 / 105.076|
|Easy 20 × 8|90.548 / 78.713|91.799 / 79.091|94.343 / 78.320|92.705 / 78.801|
|Medium 20 × 8|185.827 / 106.412|189.288 / 105.463|187.553 / 107.042|189.318 / 107.096|
|Hard 20 × 8|70.824 / 75.528|68.760 / 75.593|68.158 / 75.848|70.335 / 76.314|
|Extra 1 × 8|123.240 / 49.986|126.306 / 49.696|126.005 / 50.367|128.708 / 50.197|

1410 contains 36 additional files totaling 70,441,355 bytes with
earlier holdout hashes excluded. 16503 saves 31 bytes vs 570 and
9,823 vs 1064. It loses all eight encode trials to 1064. No claim of
general speed improvement. 1406–1408 verify 6,000 guarded cases per
candidate. Only 2, 2 and 37 summary rows differ from 1336 respectively.
Also compare the two SSE2 selections with scalar scoring over 262,144
length, phase and input combinations next to a protected page.

## 1414 | Transfer to the 659 research adapter

This is a separate 4 MiB frame comparison using the existing 715
sparse dispatch with the new 32-position selector after 4 KiB of
literals. The previous block must emit fewer than one command per
128 bytes. Keep the other parser and the wire format. Advance at
least two positions because both slots have been published. See
[the previous marker study](gap-lab.md) for 715's original low-bit
test. The new implementation uses the minimum signature instead.
The DLL is separate and the driver labels the new implementation 1414.

| Input and workers | 659 bytes | 1414 bytes | Encode ms 659 / 1414 | Restore ms 659 / 1414 | Encode wins |
|---|---:|---:|---:|---:|---:|
|Easy 20|51,560,881|51,560,869|64.493 / 63.365|36.806 / 36.753|4/6|
|Medium 1|236,699,122|236,699,092|1457.254 / 1420.727|526.374 / 531.835|4/4|
|Medium 20|236,699,122|236,699,092|176.428 / 178.667|64.875 / 64.223|2/10|
|Hard 20|594,851,986|594,618,743|45.958 / 47.353|43.508 / 43.292|1/6|
|Random 20|610,001,898|610,001,898|29.929 / 29.626|29.444 / 29.659|5/6|

The total (medium once) falls from 1,493,113,887 to 1,492,880,602
bytes, saving 233,285. Verified 10,804 frame round trips including
warmups, checked cross-reading and checksum rejection. Peak process
working set 3,024.15 MiB includes both adapters and the harness.
On hard, 22 frames got smaller, none got larger. The last worker
finished on a changed frame in all six trials for both adapters.
Median summed worker time on those frames grew from 373.312 to
419.008 ms, summed thread cycles from 936.050 to 1,054.018 million.
Classify this as a ratio result with a speed penalty. Avoid a global
rollout. Next try fewer table writes per sparse region with the same
content score, varying bucket width and selection cost independently.
Compare 659, 1414 and the new variant on all hard frames and fresh
data before advancing. No Silesia claim.

## Reproduction

Use the same AST Bench scratch setup as [1372–1392](short.md).
Snapshots in AST Bench/research1075/ID contain labID.cmd, sources,
binary and CSV. Use the current island-check.py with results/ID.csv
and archived earlier CSVs. Early snapshots name this checker
gap-check.py. The earlier independent gap study's checker was
restored from matching 1286/1287 copies and extended for 1414.

* Run orbit-run with Baseline followed by width, rounds, mask and
  modes from island-check.py. Zero rounds means a size screen.
  1393 and 1411 use 1 0 1234 0 570 and 1 0 1234 0 16503 with
  stderr as traceID.csv. Use files1410.txt for 1410 after verifying
  hold1410.csv. Record numbers here are experiment IDs, not versions.
* Run orbit-island with seed 1397 for 1397–1399, 873869 for 1409.
  Run orbit-guard with 16503, 16482, 16427 for 1406–1408 respectively.
  For orbit-cover use Baseline and 16503 or 16427 for 1412 and 1413,
  capture stderr as ledgerID.csv. The first trace attempt in 1411 is
  retained separately. The replacement aligns by byte position.
* For 1414 run eg1414.cmd and lab1414.cmd from scratch, copy
  island1414/fw.dll to encode1414.dll and run island-full.exe with
  Baseline next659.dll encode1414.dll. Validate results/1414.csv with
  both gap-check.py and island-check.py. The MSVC driver and clang-cl
  adapter use the existing optimized 948 objects. Original 659 SHA256
  e5ae0883f3a50ff55bb5ee9a6caacec86a4039715d7017cf0e93c928ce6c02ba.
  1414 SHA256 b31f65a51037f3c45f215ee53e3319aeb337c9f033aab3b9ea147dd1830baccf.
