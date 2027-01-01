# Comparing extension policies with a shared decoder

1906–1915. Local i7-12700H, Clang with Alder Lake tuning, x64
Windows. Follow [the fixed-build trials](match-end.md). No desktop,
Silesia, competitor, installer or production changes. All tests use
externally delimited RAM frames up to 4 MiB with all emitted fields.
The harness supplies boundaries and excludes file I/O. Each of the
four development classes contains 1,000 files and 610,000,000 bytes.

## Control for differences between separately compiled modules

[1906](results/1906.csv) is a DLL with the 1860, 1894 and 1900
extension policies. The policy IDs describe the algorithm, not the
original binary. Select once on each worker before the timer. Use
the same context and same reader for every policy. If two policies
call for the same extension on a given parser, dispatch to the same
template specialization. The normal and normalized parsers use 32
bytes with 1894, the original routine with 1860 and 1900. Text uses
two 32-byte comparisons for 1894 and 1900. Control uses the original
routine for all three. No internal timers in the codec.

[match-mix.cpp](match-mix.cpp) generates ground truth outside the
timers with the archived 1860 DLL. Compare every packed byte on
every run to the same reference. Restore and compare all input
bytes before the next arm. Run one warmup then all six permutations
on logical CPU 0. On twenty workers run all six orders then their
reverse sequence with automatic placement and FIFO. The two timed
classes are easy and medium. Each three-way test checks 17,520
complete frame restores, including warmup.

[1907](results/1907.csv) median encoder wall ms. Percentages are
medians of within-round changes vs control. Wins count paired
elapsed times, cycles sum all worker frame deltas per round.

|Class|Workers|Control|All wide|Text only|All Δ|Wins|Cycle Δ|Text only Δ|
|---|---:|---:|---:|---:|---:|---:|---:|---:|
|Easy|1|592.145|539.697|549.802|−8.86%|6/6|−8.23%|−7.74%|
|Easy|20|64.673|60.483|61.050|−6.99%|12/12|−5.44%|−5.65%|
|Medium|1|1435.206|1388.018|1433.919|−3.58%|6/6|−3.08%|−0.09%|
|Medium|20|187.362|183.832|186.322|−1.20%|10/12|−1.61%|+0.38%|

The 5.45% medium parallel regression of the fixed 1894 build does
not recur in this design. Shared-module results favor wide extension
on all routes. This alone cannot identify the cause of the earlier
regression. Even with the identical decoder the wall-clock changes
for all-wide runs are +1.05%, +0.42%, −0.72% and +0.59% in table
order. Medium has no seven-byte text frames. Its text-only vs control
comparison exercises identical code, an internal noise check.

## Bound the cost of excess reads

[1908](results/1908.csv) instruments the [three extension sites](scout.inc)
in a separate DLL. Verify the packet against 1860 and cross-decode.
[match-lines.hpp](match-lines.hpp) uses the observed addresses and
the true forward length to evaluate the first 8, 16, 32 or 64 bytes.
Include only probes fitting before the block end for that width.
An excess crossing occurs when the earlier source read crosses a
64-byte boundary even though the bytes up to and including the first
mismatch fit in the first line. Overlap, verification loads, cache
state, prefetch and subsequent probes affect the actual memory cost.
These are address counts, not cache misses or DRAM traffic.

|Search|Width|Eligible|Entire width equal|Cross source|Excess source|Mean excess bytes per side|
|---|---:|---:|---:|---:|---:|---:|
|Regular|16|15,364,210|13.79%|23.41%|16.07%|10.39|
|Regular|32|15,361,701|6.09%|48.44%|38.75%|24.90|
|Normalized|16|20,372,941|10.26%|23.40%|16.49%|10.87|
|Normalized|32|20,369,766|4.01%|48.40%|39.83%|25.83|
|Text|32|12,378,562|23.32%|48.43%|27.64%|17.69|
|Text|64|12,375,228|12.63%|98.44%|68.97%|44.13|

## Fewer reductions and narrower probes

[1909](results/1909.csv) tests all eight search kernels, 11,406,272
comparisons against known mismatch positions and guard pages.
The new kernel joins two equality masks into a 64-bit word. A single
trailing-zero count on the inverted word locates the first mismatch.
[1910](results/1910.csv) uses the same timing procedure as 1907.
Arm 0 uses the 1894 policy. Arm 1 (19091) applies the combined mask
on text only. Arm 2 (19092) also reduces both non-text probes from
32 to 16 bytes. Arms 0 and 1 use identical code on medium.

|Class|Workers|1894 ms|Combined ms|Combined + narrow ms|Combined Δ|Combined Δ vs narrow|
|---|---:|---:|---:|---:|---:|---:|
|Easy|1|525.693|521.043|525.822|−1.27%|−1.57%|
|Easy|20|60.628|60.834|61.069|−0.06%|−0.21%|
|Medium|1|1387.477|1406.068|1412.838|+0.72%|+0.05%|
|Medium|20|180.066|178.881|178.549|−1.10%|+0.41%|

The combined mask cuts single-core easy time in six of six trials
with 1.66% fewer cycles. On easy in parallel its time is level and
cycles rise 1.97%. Medium parallel shows an apparent 1.10% gain even
with identical code. Treat such small changes cautiously. The
narrower probe reduces excess crossings but must continue more
frequently. It loses all six easy single-worker pairs against the
combined mask without narrowing, with no consistent compensating
gain on medium. Keep the 32-byte probe.

## Fixed build and independent inputs

[1911](results/1911.csv) fixes the combined text mask and the 32-byte
probe for other searches. All 584 packets match 1860 byte for byte.
Both readers restore each other's packets. The test rejects 1,156
corruptions or truncations. [1913](results/1913.csv) adds 714 guarded
capacity checks, including 71 refusals.

[1912](results/1912.csv) uninstrumented, one warmup and four single or
six parallel pairs, alternating order, 7,008 restores. Elapsed ms
are separate medians. Percentages use paired time changes.

|Class|Workers|1860 encode|1911 encode|Encode Δ|1860 restore|1911 restore|Restore Δ|
|---|---:|---:|---:|---:|---:|---:|---:|
|Easy|1|647.781|576.651|−10.17%|237.294|248.146|+5.45%|
|Easy|20|69.808|65.130|−6.16%|38.274|38.021|−0.92%|
|Medium|1|1655.471|1658.024|−0.18%|598.334|615.584|+1.65%|
|Medium|20|196.543|193.852|−0.19%|71.417|71.446|+0.97%|

The easy encode benefit repeats. No reliable change in medium
encode. The fixed build shows a restore regression even though
the decoder source did not change. Absolute control times drift
across sessions. Do not sum speedups across trials or treat shared
reader results as a guarantee for a different binary.

[1914](results/1914.csv) fresh-process peak working set on medium
including buffers is 604.402 vs 604.418 MiB on one worker, 881.766
vs 881.770 MiB on twenty. One observation per cell.

[1915](results/1915.csv) has [96 fresh files](results/hold1915.csv)
totalling 26,023,184 bytes. There are 32 DLLs, 32 headers and 32
libraries. No matching SHA-256 in earlier hold manifests. Sources
may be related. Verify hashes before and after and all packet and
restored bytes. Each path produces 7,809,861 bytes. Sums of single
worker per-file medians after warmup, six rotations, move from
59.845 to 57.799 ms encode (−3.42%) and 21.046 to 21.116 ms restore
(+0.33%). Retain 1911 for research. Keep 1860 as the frozen control.
Next investigate the decoder separately and the excess size on hard
inputs before considering a release.

## Cumulative size on the fixed development panel

Compare [1088 single](results/1088/one.csv) and [parallel](results/1088/multi.csv)
with 1911, four 610 MB classes, same concatenation and block boundaries.
The 1088 sizes are identical in all ten observations per class and codec.
The machines differ, so compare bytes only. These are development
inputs used repeatedly for selection. This does not establish the
[frozen Silesia goal](README.md#frozen-silesia-target).

|Class|AST 1064|Zstd 4|1911|Delta vs Zstd 4|
|---|---:|---:|---:|---:|
|Easy|52,039,289|49,669,689|50,932,333|+1,262,644|
|Medium|270,577,364|240,725,708|229,791,438|−10,934,270|
|Hard|600,629,240|586,849,551|594,851,986|+8,002,435|
|Random|610,018,192|610,015,567|610,001,898|−13,669|
|Total|1,533,264,085|1,487,260,515|1,485,577,655|−1,682,860|

## Replay

Use the frozen DLLs, drivers and build commands in numeric folders
under Documents/FW3 Data/FW3 Compress/AST Bench/research1075. The
adjacent Baseline holds the four fixed panels. Run all comparisons
on the same host. Keep the saved CSVs unchanged during replay.

* 1906 and 1911 use rank1835.exe with Baseline, duo1860.dll and
  the tested DLL. 1906 defaults to its original arm for this check.
  The switched arms are verified independently by the batch driver.
* 1907 and 1910 use batch<ID>.exe with Baseline, 1860 and the previous
  DLL (1906 or 1909). Convert stdout with match-mix.py
  results/<ID>.csv <ID>.raw. The codec column identifies policy IDs.
* 1908 runs rank1908.exe with Baseline, 1860 and 1908. 1909 runs
  rank1909.exe without arguments. That guard test checks the direct
  scan primitives used by the DLL.
* 1912 uses batch1912.exe with Baseline, 1860 and 1911. Convert
  stdout with joint-batch.py results/1912.csv 1912.raw.
* 1913 runs rank1837.exe with 1860 and 1911. For 1914 append the
  mem1838.exe results with Baseline, DLL, ID and worker count to
  the 1838 header. Use 1860 then 1911 on one and then 20 workers.
* For 1915 run rank1888.exe with 1860, 1911, 1860 and the paths
  from hold1915.csv. Check source hashes before and after. The
  selection used joint-hold.ps1 -TextMix.
* mix-check.ps1 verifies DLL and result hashes and checks the
  comparisons without timing a new run.
