# First probes and continuation probes

Local Core i7-12700H, Windows x64, Clang, same 4 MiB resident frames,
fixed development classes and [1765 control](route.md). The caller
supplies frame boundaries. Include all emitted bytes. Archive indexes,
disk I/O and installation are outside this experiment.

## Cost of the short command sections

[1815](results/1815.csv) runs the 1765 code with extra counters on CPU
0. Check compressed bytes against the frozen DLL and compare each
restore with the source. Warm each frame once then take medians of
three pass totals. The two inner timestamps use RDTSCP and report
reference ticks, which differ from thread cycles. Wall times include
measurement overhead. Match counters for each frame must be repeatable
across all four passes. The first validator revision incorrectly
required identical timestamps too. The fixed validator retains the
original observations.

|Metric|Easy|Medium|
|---|---:|---:|
|Encoder ms|579.553|1563.643|
|Slot ms including counters|432.125|1080.674|
|Model setup ms|24.972|31.038|
|Setup for 1–32 commands ms|1.323|0.157|
|Short sections / commands|295 / 1,027|31 / 135|
|Short / all setup ticks|3,529,414 / 66,652,650|419,462 / 82,831,658|
|Short setup as % of total encode time|0.228%|0.010%|

Count all attempts including sections subsequently discarded.
[1813](relay.md) counted only the 309 short sections in the final
packets. The timing includes 326 attempts. Even eliminating setup on
all these attempts would leave most encoding costs unchanged. Retire
the proposal for a separate short format at this point.

## Where the search succeeds

Count a probe pair once. An initial probe starts immediately after
a completed match or at the start of the block. A continuation probe
follows a miss. Hits include the recent-distance test at offset two.
Chained matches are counted separately.

|Event|Easy|Medium|
|---|---:|---:|
|Probe pairs|21,754,828|94,334,835|
|Initial|14,983,553|31,470,501|
|Initial hits|12,772,507|17,543,190|
|Hit rate on initial|85.24%|55.75%|
|Hit rate on continuation|32.65%|22.15%|
|All hits|14,983,406|31,468,761|
|Recent distance|1,137,957|9,025,700|
|Hit shorter than 12 bytes|39.69%|75.09%|
|Backtracked before probe start|238,295|2,267,103|
|Additional chained commands|635,217|974,078|

The two phases have different branch probabilities. Initial matches
can extend left by at most one byte since the left search position
is already at the literal anchor. The right candidate and the recent
distance can each extend one byte under the existing rules. The
continuation can go back farther. This motivates splitting the loops
while keeping the input, hash table, match choices and token issue
identical.

## Isolated loop variants

[1816](results/1816.csv) takes the two policies used by the current
direct writer, regular mode 285 with experiment 573 and normalized
mode 290 with experiment 650. [scout.inc](scout.inc) shares the
original index, entry representation, full key check and history
widths. Read both old entries before either write. Keep repeat,
left and right priority, backtracking, chained matches, and both
backfills. The normalized probe already verifies six bytes using
the index, tag and source. Keep that exact check. The select variants
test both tags, verify the preferred candidate and retry the right
candidate on a left collision.

The instrumented driver places all eight functions in one DLL.
For each frame rotate the starting index, reverse the middle of
three passes, move the destination across cache lines and verify
all output bytes against 1765 before restoring them. CPU 0, 7,008
encodes with restores. The figures are medians of the three pass
sums. Elapsed times in ms, thread cycles in millions.

|Method|Easy Slot|Medium Slot|Easy encode|Medium encode|Easy cycles|Medium cycles|
|---|---:|---:|---:|---:|---:|---:|
|0 original|414.261|976.908|561.935|1464.792|1490.711|3899.047|
|1 compact loop|409.782|948.921|557.674|1440.976|1489.631|3828.581|
|2 separate initial|407.128|934.124|557.437|1429.108|1482.965|3807.439|
|3 also unroll continuation twice|410.261|1045.271|557.922|1548.966|1493.652|4123.813|
|4 select both tags, single loop|419.214|962.611|568.804|1454.682|1503.255|3870.471|
|5 separate, select initial|417.711|942.014|567.834|1443.646|1495.277|3819.992|
|6 separate, select continuation|408.328|943.559|560.245|1440.882|1484.839|3818.760|
|7 separate, select both|416.658|965.603|566.588|1461.064|1502.017|3870.294|

The compact loop accounts for part of the gain. Isolate it in
[1817](results/1817.csv) and the initial split in
[1818](results/1818.csv). Unrolling and tag preselection cannot
improve both classes over the simple split. Preserve the original
code path for other policies in the experiment harness.

## Checks outside the instrumented DLL

Both candidates produce byte-identical packets on 584 frames across
2,440,000,000 bytes. Total size 1,485,834,915 including the maps,
tables and checksums emitted by the codecs. Check cross-restores and
1,156 malformed packet rejections per candidate. [1819](results/1819.csv)
adds 714 boundary cases with 71 capacity refusals and 453 private
packets. [1820](results/1820.csv) measures peak working sets for
medium in separate processes including resident input.

|Workers|1765 MiB|1817 MiB|1818 MiB|
|---|---:|---:|---:|
|1|604.414|604.418|604.418|
|20|882.270|882.281|881.777|

[1821](results/1821.csv) warms the three DLLs once. Rotate the order
for three one-worker and six 20-worker trials per class. FIFO, 9,636
checked restores. Times are medians in ms, encode / decode. Changes
are median paired percentages for encode time.

|Input and workers|1765|1817|1818|1817 change|1818 change|
|---|---:|---:|---:|---:|---:|
|Easy 1|620.110 / 221.292|586.238 / 216.340|567.942 / 210.347|−5.35%|−8.41%|
|Easy 20|65.438 / 36.561|64.971 / 36.568|65.877 / 36.359|−0.71%|+1.46%|
|Medium 1|1494.307 / 551.534|1431.340 / 542.634|1475.341 / 551.224|−2.73%|−0.65%|
|Medium 20|179.859 / 66.196|179.441 / 66.529|178.042 / 66.175|−0.55%|−2.56%|

[1822](results/1822.csv) rotates through all six orderings on CPU 0
for each frame after warmup. 6,132 successful restores. Use medians
of paired pass changes and separately count wins on medians for
each frame. Negative is faster.

|Class|DLL|Encode|Encode cycles|Decode|Decode cycles|Frames faster to encode|
|---|---|---:|---:|---:|---:|---:|
|Easy|1817|−0.73%|−0.08%|0.00%|+0.30%|75 / 146|
|Easy|1818|−0.67%|−0.28%|+0.11%|+0.05%|80 / 146|
|Medium|1817|−1.86%|−1.90%|+0.23%|+0.60%|141 / 146|
|Medium|1818|−2.41%|−2.27%|+0.01%|+0.11%|146 / 146|

The large easy improvement in 1821 does not survive the paired
comparison. On medium the split wins all six passes in encode time
and cycles. The 1818 vs 1817 medium cycle change is −0.28%. Most of
the gain over 1765 therefore comes from the tighter loop shared by
the two candidates. For 149 of 150 frames with more continuation
probes than initial probes, 1818 reduces median time. This grouping
overlaps heavily with data class and does not establish causation.

## Independent files and boundary behavior

[1823](results/1823.csv) uses a new [manifest](results/hold1823.csv)
excluding earlier file hashes. 36 files, 30,615,512 input bytes,
12,521,320 compressed bytes. [1824](results/1824.csv) through
[1828](results/1828.csv) reuse earlier panels. Check hashes
before and after each run. One warmup and six timed iterations
per file frame. Sum the medians of each frame in ms. The combined
270 distinct hashes include 234 previously used files.

|Panel|Files|1765 encode / decode|1817 encode / decode|1818 encode / decode|
|---|---:|---:|---:|---:|
|1823 new|36|74.366 / 25.882|72.779 / 26.244|72.941 / 26.168|
|1524|52|202.667 / 69.458|198.009 / 69.898|198.030 / 69.754|
|1700|48|230.227 / 83.598|225.474 / 84.200|224.625 / 83.910|
|1607|50|33.807 / 11.036|33.749 / 11.116|33.766 / 11.065|
|1717|43|88.126 / 30.955|86.206 / 31.179|86.622 / 31.177|
|1740|41|161.224 / 54.901|155.952 / 55.192|157.152 / 54.974|
|All|270|790.416 / 275.830|772.169 / 277.829|773.137 / 277.048|

1817 wins 232 files, 1818 wins 227 on encode. Aggregate encode
time falls 2.31% and 2.19%. Aggregate restore time rises 0.72%
and 0.44% respectively despite identical encoded bytes and no change
to the decoder source. Do not infer a decoder speedup.

[1829](results/1829.csv) tests left and right no-access guard pages
with read-only sources, four patterned families, eleven distances,
fourteen sizes including both sides of block boundaries. Compare
every candidate packet to 1765 and restore in both directions.
All 1,232 cases pass, including 1,066 with private command tags.

## Parallel noise control

[1830](results/1830.csv) loads the unchanged 1765 DLL twice under
separate names. Verify identical SHA-256 and distinct module handles.
Use 1818 for the third arm. One warmup followed by all six permutations
in forward and reverse order. 20 workers, 11,388 checked restores.
For each trial use the mean time of the two controls as denominator
for both the candidate change and the absolute control difference.
Report medians across all twelve trials.

|Class|Operation|Change|Absolute control spread|Faster than both|Cycle change|
|---|---|---:|---:|---:|---:|
|Easy|Encode|−0.67%|3.21%|5 / 12|+0.51%|
|Easy|Decode|+0.30%|1.66%|4 / 12|−0.66%|
|Medium|Encode|−1.33%|2.34%|7 / 12|−0.67%|
|Medium|Decode|−0.09%|2.54%|3 / 12|+1.39%|

None of the changes exceeds the typical difference between identical
copies. This is a noise diagnostic, not a statistical significance
test. No confirmed 20-worker speedup.

## Efficiency core

[1831](results/1831.csv) repeats the frame permutations of 1822 on
the first single-threaded physical core with a lower efficiency class.
This is logical CPU 12, class 0. Check affinity before and after each
encode and decode pair. The driver performs 6,132 verified restores.

|Class|DLL|Encode|Encode cycles|Decode|Decode cycles|Frames faster to encode|
|---|---|---:|---:|---:|---:|---:|
|Easy|1817|−0.85%|+0.03%|−0.45%|−0.13%|68 / 146|
|Easy|1818|−4.22%|−0.34%|+2.57%|−0.02%|92 / 146|
|Medium|1817|−3.66%|−1.43%|+2.22%|+0.12%|116 / 146|
|Medium|1818|−2.17%|−2.33%|−0.06%|+0.10%|142 / 146|

Elapsed times on the efficiency core fluctuate strongly. For easy
encode on 1818 the paired median of pass changes is −4.22% but the
ratio of sums of frame medians is only −0.40%. Prefer the latter
for assessing typical work alongside cycle counts. Medium encode
cycles fall in all six orders on both core types.

## Decision

Advance 1818 as an experimental encoder candidate. Keep the 1765
control and the compact 1817 variant. Both are needed to separate
loop organization from initial probe specialization. Neither changes
size, and the panel decode cost means this is not a universal win.
The next opportunity is reducing work in the continuation loop,
especially after repeated misses. Measure whether a miss leads to
a further miss conditional on run length and probe phase. Count
how many probes supply later matches through their insertions
before dropping any writes. The unconditional two-step version
already lost time. Keep the stream unchanged for scheduling trials.

## Reproduce

Use the matching snapshot folder under AST Bench/research1075
and the dependencies and scratch layout from [Route](route.md).
The local command files record the exact compiler options and paths.
Run br<ID>.cmd for 1815–1818 and copy duo<ID>/duo.dll to
duo<ID>.dll in scratch. Compile the drivers with lab<ID>.cmd.
Save stdout in results/<ID>.csv except for the two batches.

* 1815–1818 take Baseline, duo1765.dll and the corresponding
  research DLL. Use rank<ID>.exe. For 1815 the extra counters
  are returned through the separate takeScout function.
* 1819 and 1829 take DLLs 1765, 1817 and 1818 in order. For
  1820 append mem1820.exe output to the 1491 header. Pass
  Baseline, DLL, numeric ID and worker count. Use the same order
  for one worker then twenty.
* 1821, 1822 and 1831 prepend Baseline to the three DLLs.
  Run batch1821.exe to 1821.raw. Convert with stride-batch.py
  results/1821.csv 1821.raw. For 1822 and 1831 use rank<ID>.exe
  with separate stderr for the selected efficiency core.
* 1823–1828 run hold<ID>.exe with the three DLLs then all input
  paths in manifest order. Use hold1823, hold1524, hold1700,
  hold1607, hold1717 and hold1740 in that order. Check SHA-256
  before and after. Keep hold1823.csv fixed for reproduction.
* 1830 runs batch1830.exe with Baseline, duo1765.dll, a byte copy
  named clone1765.dll and duo1818.dll. Redirect to 1830.raw.
  Convert with scout-null.py results/1830.csv 1830.raw.
* Run scout-check.ps1 to recheck all archived result hashes,
  DLL hashes and CSV invariants and print the grouped analysis.
  The Archive parameter accepts the root of the snapshot folders.
  Each paired tuple in scout-study.py gives wins, observations,
  median percent change and percent change of sums.

No changes to production, released archives, desktop runs or the
Silesia comparison. The output size on Silesia remains unverified
for this research branch.
