# Physical cores and parallel frame dispatch, 1213–1219

Local i7-12700H only. No desktop runs, external lzbench measurements,
installer changes or new frame formats. The control is the archived
573 DLL from [1184](worker-cost.md). [620](walk-lab.md) appears only
in 1213. The scheduling policy is isolated in [cost-order.hpp](cost-order.hpp).
The Windows harness uses a single processor group. CPU ids, the number
of physical cores and the caller's maximum concurrency come from
outside the policy. This is an experiment, not an app default.

## Measurement

Use the MSVC environment from 1192, /std:c++20 /MD /O2 /EHsc
/DNOMINMAX /DBENCH_REMOVE_AOCL, include the directory containing
codecs.h and lzbench/bench. Snapshots, commands, DLLs, binaries and
logs are under AST Bench/research1075 by ID. Use the 1216 snapshot
for the revision before the 16-frame screen. For 1219 add
/DBALANCED_QUEUE. Save stdout as results/ID.csv. Run core-pair.exe
with no arguments to capture [topology](results/cpus1213.csv). Then
use Baseline next573.dll as the two arguments except as noted below.
Validate with py -B core-queue.py results/ID.csv from this directory.
Keep the prior 1209, 1211 and 1212 data for the independent checks.

All inputs are read into RAM before starting. A persistent barrier
pool dynamically claims 4 MiB frames except in the fixed 1213 test.
Every frame keeps its original index, boundary and output buffer.
Each measured phase includes ordering, dispatch, the selected codec,
per-frame cycle and wall probes and final synchronization. In 1213–15
placement and initial readiness are outside timing. In 1216–19 they
are inside, including restoration of normal affinity before decode.
Pool/context creation, input reads, verification, output poisoning,
logging and process peak queries are outside. Peak working set includes
the entire harness, two contexts per worker, input, reserved output,
decoded data and a persistent packed reference. No per-codec memory
comparison is implied. Times are milliseconds, medians after one
warmup for each mode. CPU cycles cover worker frame calls only.
Tail is the last finish minus the mean last finish of active workers.

The driver compares every frame's compressed bytes to the first FIFO
pass and every restored batch to the original input, including warmups.
The validator also checks trial order, topology, frame counts, packed
lengths, time ordering and pinned processor ids. 72,504 frame round
trips across the seven runs include repeated data. No mismatch.

## 1213 | Equal work on six workers

[core-pair.cpp](core-pair.cpp), append next620.dll. Use the first 48
medium frames and worker index modulo six fixed by frame. Move only
workers 3–5 onto the SMT siblings of workers 0–2. Six rotating trials.
[Raw results](results/1213.csv).

| Codec | Physical cores | Encode | Decode |
|---|---:|---:|---:|
|573|6|97.927|34.525|
|573|3|146.090|48.273|
|620|6|98.008|33.729|
|620|3|145.535|47.642|

The three unchanged workers provide 17 regular and 7 normalized frames.
From the [offline audit](results/1209/walk-audit.csv), 573 has two
logical writes per paired probe and up to two additional writes per
non-chain match before the end guard. The bounds count aliases, omit
initialization and exclude hardware effects. Source checks omit the
recent-distance path. The 620 tag differs so these counts apply to
573 only.

| 573 input | Slot write bounds | Source checks | Median encode cycles per probe alone / sharing |
|---|---:|---:|---:|
|Regular, 68 MiB|24,544,428–32,226,492|2,646,067|39.03 / 66.67|
|Normalized, 28 MiB|8,111,350–10,446,086|805,844|49.05 / 76.10|

This establishes contention when sharing cores under this workload.
It does not isolate cache misses, clock changes or memory bandwidth.

## 1214–1215 | Separate concurrency from dispatch order

[core-width.cpp](core-width.cpp), [1214](results/1214.csv). Five
rotating trials of FIFO with 20 unpinned, then 14, 16, 18 and 20
pinned workers. Fill one per core before adding siblings. At 14 the
610 MB medium encode fell from 213.405 to 194.140 ms, but the
51-frame mix rose from 38.832 to 42.240 ms and medium decode from
65.485 to 67.257 ms. Do not reduce concurrency unconditionally.

[core-order.cpp](core-order.cpp), [1215](results/1215.csv). Six
rotations. Mode 0 FIFO, 1–2 previous weighted order, 3–5 new order.
Encode uses 20 default except modes 2 and 4 pinned to 14 physical
cores and mode 5 unpinned at 14. Decode always uses 20 default.
Estimate effort by profile and occupancy of 1,024 bits hashed from
512 four-byte samples across eight windows. Dispatch expensive frames
first. Decode uses existing frame type and length only.

| Encode | FIFO | Weighted 20 | Weighted 14 | New 20 | New 14 | New loose 14 |
|---|---:|---:|---:|---:|---:|---:|
|First 51 medium frames|71.591|72.804|75.009|72.828|72.216|71.209|
|Interleaved 17 each easy, medium, hard|40.480|39.749|36.394|37.828|34.804|37.215|
|Full medium|226.644|225.921|205.269|227.384|204.898|211.890|

## 1216–1219 | Automatic choice including placement time

[core-final.cpp](core-final.cpp). Mode 0 FIFO, 1 previous weighted,
2 automatic. Each 610 MB set concatenates 1,000 numbered files.
The 213,909,504-byte mix reuses development data and is reported
separately. For sufficiently large or varied jobs with at least one
general frame per physical core, restrict encode to physical cores
when SMT is available. Reorder heterogeneous batches. Keep all workers
for decode. No user choice, training files or stored model.

[1216](results/1216.csv) reduced mixed encode by 10.64% but increased
easy time 6.17%. [1217](results/1217.csv) screens up to 16 equally
spaced frames first and reuses those profiles. Leave majority text
and all-sparse samples in FIFO order with normal concurrency. Easy
still measured 3.91% slower despite the same order and concurrency.
All three-mode runs to this point use six cyclic rotations.

[1218](results/1218.csv) used the identical 1217 executable on
[192 separate System32 DLLs](results/hold1218.csv), sorted by name
after excluding prior manifest names, 1 MiB to under 4 MiB per file.
Pass the System32 directory, next573.dll and the manifest basenames
in order. Verify hashes first. No DLL is loaded from the corpus.
The 372,390,064 input bytes yielded 146,145,047 packed bytes. Encode
133.957 / 132.039 / 126.944 ms with 5/6 wins against FIFO and 6/6
against weighted. Decode 43.035 / 42.861 / 43.065 ms. Peak 1,366.5 MiB.
Treat this batch as spent. It covers a single binary-heavy distribution.

[1219](results/1219.csv) checks all six permutations twice in mirrored
order, with a runtime assertion for FIFO order and unpinned assignment
when the early screen fires. Peak 2,423.4 MiB. Median times below.

| Input | FIFO encode | Auto encode | Wins | FIFO decode | Auto decode | Wins |
|---|---:|---:|---:|---:|---:|---:|
|Easy|66.192|66.331|6/12|38.044|38.085|6/12|
|Medium|213.309|208.963|9/12|67.195|66.958|5/12|
|Hard|46.024|42.734|8/12|44.148|44.463|6/12|
|Random|29.681|29.815|4/12|29.738|29.646|6/12|
|Mix|43.122|37.939|12/12|18.015|16.588|10/12|

For the four disjoint sets take the median of sums by trial index,
excluding the mix. Sets ran separately. This is not a contiguous
archive timing. Encode 355.953 / 357.093 / 352.993 ms. Decode
179.544 / 179.794 / 180.045 ms. All methods give 1,493,502,341 B.
Automatic won just 6/12 aggregate encode and 4/12 aggregate decode
comparisons against FIFO. Easy differences did not persist. Mixing
improved the most, with encode tail falling from 9.008 to 2.732 ms.
Medium tail rose from 6.818 to 12.276 ms. Restricting width has a cost.

## Decision

Keep 573 as control. Retain the policy for mixed workload research.
No general speed claim. This queue cannot change external lzbench's
fixed scheduler. The next codec experiment should target work per
probe under independent frame scheduling. Compare write reduction
against loss of later hits, including the cost of detecting redundant
stores. Reuse the audit and review previous sparse table experiments
before implementing. Preserve the frozen [Silesia results](results/silesia.csv).
