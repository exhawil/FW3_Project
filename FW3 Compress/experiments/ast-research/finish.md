# Restore dispatch and a direct reader for FW3 private blocks

1780–1791. Local i7-12700H, Clang targeting Alder Lake for DLLs.
Follow [1765](route.md), 4 MiB external RAM framing. The 4,000 files
are grouped in four 610,000,000-byte sets. All packet data and digests
are counted. No archive index, file I/O, desktop, Silesia, competitor or
shipping changes.

## Where does 20-worker time go?

[finish-tail.py](finish-tail.py) groups parallel decode records by run.
Divide the sum of elapsed time inside frame calls by worker count.
Subtract that from wall time for slack. A thread can be preempted
inside a frame, so this measures elapsed intervals, not CPU utilization.
Measure the latest first start and final stop minus median stop.
An unused worker is assigned wall time as its first start. All
statistics use medians, components need not add to the median wall time.

On [1779](results/1779.csv) medium, 1765 has 68.068 ms wall vs
67.116 for 1758. Its slack is 6.940 vs 6.022 ms and measured cycles
total 3194 vs 3272 million. The final finish spread is actually smaller
at 2.637 vs 2.844 ms. One 1765 worker first takes work at 31.83 ms.
The average sum of gaps between frames per worker is about 0.03 ms.
[1768](results/1768.csv) has the opposite wall ranking. Investigate
dispatch variability before attributing this to the codec.

[1780](results/1780.csv) holds the DLL, worker pool and all packets
constant. Verify all output bytes on every pass and compare the packed
buffers before and after. Eight balanced orders after warmup. Compare
ordinary FIFO, descending estimated cost from core-order.cpp, affinity
and width. Estimate raw/8 plus packed capped at raw/2 for non-sparse
frames. Placement changes happen outside the timer. Planning, the
start barrier, queue and finish barrier are inside. There are 24,696
frame restores across easy, medium and a 51-frame interleaving from
wave-input.hpp. Times in ms.

|Workers|Placement|Order|Easy|Medium|Mixed|
|---|---|---|---:|---:|---:|
|20|OS|FIFO|35.946|66.854|18.003|
|20|OS|Weighted|36.033|66.375|16.271|
|20|Pinned|FIFO|36.368|65.721|18.289|
|20|Pinned|Weighted|36.263|66.466|16.364|
|14|OS|FIFO|36.511|71.392|17.141|
|14|OS|Weighted|37.178|69.715|16.757|
|14|Physical|FIFO|35.917|66.712|18.887|
|14|Physical|Weighted|35.473|66.800|16.229|

Pinning 20 cuts the median latest first start from 20.887 to
0.194 ms on medium FIFO. The median paired time change is only
−1.24% (7/8 wins), and easy costs 0.46% more. Late starts can
overlap useful work on sibling threads. No universal pinning rule.
Weighted OS placement wins all eight mixed trials at −7.69%.

## Remove the generic Zstd block loop for research tags 238 and 239

[finish-reader.hpp](finish-reader.hpp) checks the known-size single
segment envelope emitted by this writer, walks the block descriptors,
handles raw and RLE blocks, parses standard literal headers, calls the
FW3 Wide decoder and runs private commands directly into contiguous
history. The small standard Huffman path still uses the bundled HUF
library, including repeated table reuse within a frame. A new reader
starts without a previous table. Keep the old checksums and address
inverse. This does not remove the Zstd encoder, context allocations,
non-private decoder or general library dependency. Research only, for
the local BMI2 target and the writer's exact framing subset.

[1781](results/1781.csv) copies raw sections to scratch, while
[1782](results/1782.csv) passes direct literal views with the bounded
691 copier. All 584 packets match 1765 for each build. Both cross-read
and reject 1,156 negative probes each. [1783](results/1783.csv) tests
714 guarded combinations with 453 private tags and 71 zero results.
[1787](results/1787.csv) right-aligns input and output against guards,
tests every easy and medium packet with both readers, verifies normal
decoding before and after the errors and checks input immutability.
The 29,116 rejections include short headers, reserved kinds, impossible
block lengths, premature end markers and sampled tail truncations.
1,168 valid restores. These tests do not establish general malformed
input safety.

[1784](results/1784.csv) uses separate medium processes with buffers.
Peak working set at one worker is 604.42 / 604.47 / 604.46 MiB for
1765 / 1781 / 1782. At twenty it is 882.27 / 882.01 / 881.95 MiB
and peak charge is 889.06 / 889.49 / 889.41 MiB. New per-thread HUF
storage is 18,948 bytes. Each new DLL grows by 20,992 bytes.

[1785](results/1785.csv) uses the [1768](route.md) batch protocol.
Median encode / restore ms. Identical 1,485,834,915 bytes over all
four classes. 9,636 restores.

|Class|Workers|1765|1781|1782|
|---|---:|---:|---:|---:|
|Easy|1|574.878 / 218.283|574.909 / 213.886|582.234 / 217.682|
|Easy|20|65.196 / 35.838|64.661 / 35.888|65.826 / 36.082|
|Medium|1|1483.089 / 544.902|1448.259 / 540.854|1488.841 / 542.061|
|Medium|20|183.719 / 66.108|183.101 / 65.379|180.076 / 65.487|

1781 shows −2.87% / −0.61% paired median single decode time in
the batch, both with 2/3 wins. [1786](results/1786.csv) checks all
six per-frame orders on CPU 0. The time gain disappears. Decode
cycles increase 2.58% / 0.35% for 1781, losing six of six on each.
1782 adds 2.66% / 0.11% vs 1765. The medium direct view recovers
0.25% vs 1781. This change alone cannot justify replacing 1765.
No encoder logic changed in these two readers. Binary layout and
run variability can also affect wall time.

[1788](results/1788.csv) uses a [new file panel](results/hold1788.csv).
36 files with 34,497,328 input bytes produce 14,588,913 bytes each
run. Six rotations after warmup. 756 byte-verified restores. Sums
of frame medians in ms are 86.236 / 29.711, 82.678 / 29.669 and
82.770 / 29.592. Preserve the independent reader for further work.
Keep 1765 as speed control.

## Does reserving lighter frames for the end help?

[1789](results/1789.csv) compares FIFO, full weighting, a stable
split placing sparse frames last and a three-way split that also
puts transformed frames first. [finish-order.hpp](finish-order.hpp)
uses two linear passes with constant extra space. Split only if
there are at least half a pool of both sparse and standard work
(including private non-sparse blocks). 20 OS-placed workers.
Twelve balanced trials after warmup. Check each permutation and all
40,612 restored frames. The four-class mix rotates the four classes
starting from their first 200 MB file. Median wall ms.

|Layout|FIFO|Weighted|Sparse last|Mapped first|
|---|---:|---:|---:|---:|
|Easy|36.488|36.580|37.053|36.592|
|Medium|66.590|66.501|66.532|65.971|
|Hard|42.328|42.018|42.356|42.034|
|Random|28.909|28.707|28.870|28.932|
|Three classes, 51 frames|17.944|16.344|16.756|17.320|
|Four classes, 146 frames|40.438|41.831|40.287|40.487|

The full sort reduces median paired time by 8.89% on the short mix
but adds 2.57% on the longer mix. Stable splitting gives −4.91%
and −0.54%. Repeat with changed order before deciding.

[1790](results/1790.csv) replaces the last arm with at most one wave
of sparse frames reserved at the end by advancing non-sparse work
into the vacant slots. Also compare packet equality across three
permutations of the exact same four-class data. 33,020 restores.
Median paired time changes vs FIFO, negative means faster.

|Layout|Weighted|Sparse last|Reserve|
|---|---:|---:|---:|
|Three classes, 51|−4.16%|−1.00%|−0.93%|
|Four classes, 146|+1.94%|+1.24%|+0.61%|
|Grouped by class|+1.40%|+0.16%|+1.38%|
|Reversed groups and frames|+1.54%|+0.29%|+1.10%|
|Shuffled|+0.77%|−2.60%|−1.40%|

For the shuffled case full sorting cuts the finish spread from 3.677
to 0.599 ms but costs 0.77% overall. Reject optimizing the spread
alone. Neither the sparse split nor reservation consistently wins.

## Test an automatic decision on 24 layouts

[1791](results/1791.csv) fixes the decision before testing. Sort
using mode 1 only for queues longer than one worker wave, no more
than four waves and at least half a wave of both sparse and other
jobs. Otherwise run FIFO. Test 23, 39, 57, 77, 89 and 120 full frames
for each of four repeating class sequences, using zero-based class
indices 012, 123, 0123 and 01. Each class starts after its first
200 MB file. Reuse within the development set is deliberate. The
layouts overlap, and this is not an independent corpus. Frame
contents and filenames never enter the selection rule. All scheduling
decisions are checked against the reference order. Modes 0–2 are FIFO,
full weighting and stable sparse split, mode 3 uses automatic selection.
Timing includes the header test. Each layout has 12 measured passes
after warmup in a balanced four-mode design. Verify 84,240 restores.

For each trial index sum elapsed time over layouts with the same
decision. Compare those sums pairwise and take the median change.
These layout sums measure separate runs, not a single archive.

|Selection|Layouts|FIFO ms|Weighted ms|Stable ms|Auto ms|Weighted vs FIFO|Auto vs FIFO|
|---|---:|---:|---:|---:|---:|---:|---:|
|Active|10|176.642|168.573|169.933|171.065|−4.60% (12/12)|−3.05% (12/12)|
|Inactive|14|375.381|365.060|370.547|376.091|−2.92% (12/12)|+0.42% (5/12)|
|All|24|551.941|533.726|539.880|546.922|−3.42% (12/12)|−0.95% (11/12)|

The active rule beats FIFO in eight of its ten layout medians.
For 39 frames alternating 123, it saves 8.25% (12/12). For 77
frames alternating 0123 it costs 1.39% (5/12). Modes 1 and 3 produce
the same order when active. Mode 3 adds a short eligibility scan.
OS scheduling noise is visible even on identical orders. The inactive
set misses benefits on 01 layouts with no sparse frames, so the
sparse count alone is insufficient. Keep the automatic rule experimental.
Do not promote unconditional sorting given the large-layout losses
in 1789 and 1790. Next compare the dispersion of estimated per-frame
costs with the current tail cost, including non-sparse workloads.
No speed claim for the frozen desktop target.

## Replay

Use [run.md](run.md), AST Bench/research1075/<ID> snapshots,
br<ID>.cmd for each new DLL and lab<ID>.cmd for each driver.
The DLL hashes are SHA-256.

* 1781 19E0F30644AEC8280A30BFD15C2A6266905247D79088393F7350883AA9554A60
* 1782 9AA00CAF0697975C2F1CB726531F1E6E1960C76C20BD43E437E59948CF517DB3

Save stdout in results/<ID>.csv and pass that path to the named
validator. Use rank<ID>.exe unless specified. DLL order is 1765,
1781, 1782 when all three are required.

* Run finish-tail.py on results/1768.csv and results/1779.csv.
* 1780, 1789 and 1790 use finish<ID>.exe with Baseline and 1765.
  Use finish-check.py. The 1790 replay driver holds two batches at
  once to compare every permuted packet with the original.
* For 1791 use finish1791.exe with Baseline and 1765, saving the
  raw log. Pass it to finish-short.py after the results/1791.csv path.
* 1781–1782 take Baseline, 1765 and their own DLL. 1783 takes just
  the three DLLs. 1784 follows the 1769 memory protocol. Use
  stride-check.py for these four.
* 1785 and 1786 follow 1768 and 1770 respectively. Prepend Baseline
  to the three DLL arguments. Use batch1785.exe, passing the raw log
  to stride-batch.py after the target CSV. Use ticket-check.py for 1786.
* 1787 takes Baseline then three DLLs. 1788 takes the three DLLs
  and the ordered paths in results/hold1788.csv with hold1788.exe.
  The initial sample used phrase-hold.ps1 before any timing.
  Check SHA-256 before and after. Use finish-proof.py for both.
