# Measuring command issue inside the match finder

Local Core i7-12700H, Windows x64, Clang with Alder Lake tuning.
The [1765 control](route.md) and FIFO remain frozen. Same four
610,000,000-byte classes in RAM, with 146 externally delimited 4 MiB
frames per class including the short tail. The byte totals include all
headers, dictionaries, maps and checksums emitted by the codec. The
caller supplies frame lengths. There is no archive index, disk I/O
or UI in these measurements. The target here is the time spent
emitting a command after selecting a match. Decoder logic stays fixed.

## Two different costs for the same operation

[1801](results/1801.csv) replays commands extracted from 1489. These
predate changes to Wide and are a screening workload. The first
15,618,575 commands are easy and the other 32,442,677 are medium.
For each section reset the tape, issue its commands, then check all
symbols, residuals including overflow words, frequency bins and final
distance history. Rotate the starting mode. Include reset in the timed
call. The driver first checks 131,072 artificial pairs spanning both
length ranges. The initial build hit a Windows macro collision and
produced no measurements.

In [relay.hpp](relay.hpp) bit 1 merges the distance alphabet symbol
and extra bit count before applying the three repeat overrides.
Bit 2 extends the length tables with residuals and context offsets.
Bit 4 shares the short-length test. Bit 8 builds the histograms from
the finished tape. Only 0.908% and 0.169% of length pairs need either
length index above 255. Time in ms, one pass per method.

|Method|Easy|Medium|
|---|---:|---:|
|Original 23|71.931|148.122|
|Merged distance|68.197|143.258|
|Extended tables|80.804|185.706|
|Shared test|79.733|164.428|
|Deferred counts|74.193|164.154|
|Merged distance and deferred counts|66.254|128.149|

[1802](results/1802.csv) places the work back in Slot. Compare all
encoded bytes to 1765, restore every frame and compare to the input.
Three rotated orders per frame, middle one reversed, 7,008 trials on
CPU 0. Check the counters against 1763. Entries are medians of the
three sums, in ms. Here bit 1 merges distance, bit 2 defers counts
and bit 4 specializes literal runs up to 16 bytes when at least 16
source bytes remain. 99.138% and 91.368% of runs in 1801 met the
length cutoff.

|Mode|Easy Slot|Easy total|Medium Slot|Medium total|
|---|---:|---:|---:|---:|
|0|409.368|555.350|974.352|1457.447|
|1|407.945|554.182|968.031|1450.550|
|2|418.736|567.051|984.630|1466.258|
|3|415.380|562.129|980.018|1460.558|
|4|413.963|560.298|964.299|1446.834|
|5|410.610|557.106|971.775|1453.371|
|6|418.137|565.163|994.076|1475.768|
|7|426.115|572.374|986.891|1471.637|

The isolated winner adds a tape scan. Its measured cost shifts into
Slot with the full parser running. Moving histogram work out of the
inner loop has no demonstrated benefit there. Keep mode 1 for the
small gain in both classes and mode 4 for the fastest medium result
in this screen. Test separately without timers in the parser.

## Removing the instrumentation

[1803](results/1803.csv) uses mode 1 and [1804](results/1804.csv)
uses mode 4. Both encode all 2.44 GB to the exact 1,485,834,915 bytes
of 1765, including tags 238 and 239. Cross-read all 584 frames in
both directions. Each build rejects 1,156 checksum, truncation or
dictionary trailer probes. [1805](results/1805.csv) checks all 714
guarded buffer cases, including 71 with no packet written and 453
private packets. [1806](results/1806.csv) measures separate processes
on medium, including the resident input. Peak working sets for 1765,
1803 and 1804 are 604.426, 604.410, 604.422 MiB on one worker and
882.277, 882.344, 882.328 MiB on twenty. All peak charges stay
within 0.5 MiB of control at the same worker count.

[1807](results/1807.csv) warms once then rotates the three DLLs in
three single and six parallel runs. 9,636 restores including warmups.
Cells give median elapsed ms for encode / decode. Paired changes are
medians of same-trial ratios.

|Input and workers|1765|1803|1804|1803 encode change|1804 encode change|
|---|---:|---:|---:|---:|---:|
|Easy 1|578.597 / 207.654|581.106 / 215.340|589.914 / 212.672|−0.52%|+2.44%|
|Easy 20|65.927 / 35.726|66.452 / 36.333|66.986 / 35.967|+0.30%|+0.66%|
|Medium 1|1600.530 / 550.272|1470.302 / 547.814|1493.759 / 559.514|−8.74%|−7.59%|
|Medium 20|179.791 / 65.403|179.323 / 67.096|180.017 / 65.893|−0.13%|+0.69%|

The large single-worker gain on medium warrants a check. The three
control encode runs consumed 4,239 / 4,115 / 4,299 million thread
cycles. 1803 consumed 3,862 / 3,957 / 3,881 million. In parallel it
won only three runs out of six on both inputs.

[1808](results/1808.csv) holds CPU 0 fixed and rotates through all
six permutations within each frame after a warmup. Move the buffers
by cache lines. Check identical packets and 6,132 restores. Paired
changes for the six pass totals follow.

|Class|Candidate|Encode|Encode cycles|Decode|Decode cycles|
|---|---|---:|---:|---:|---:|
|Easy|1803|+1.98%|+1.30%|+0.11%|+0.17%|
|Easy|1804|+0.76%|+0.64%|+0.20%|+0.22%|
|Medium|1803|−0.59%|−0.37%|+0.11%|+0.41%|
|Medium|1804|−0.48%|−0.45%|−0.29%|−0.04%|

The medium 1765 cycle median falls to 3,878 million in this test.
The difference in 1807 largely disappears. The data cannot identify
the cause of the slow control runs. On a median per frame, 1803 wins
20 of 146 easy frames and 99 of 146 medium frames. 1804 wins 34 and
90. Neither is an across-the-board improvement.

[1809](results/1809.csv) uses a [fresh manifest](results/hold1809.csv)
of 24 DLLs and 12 SYS files. Check hashes against earlier manifests
and before and after the run. All three DLLs produce identical packets,
18,830,114 bytes for 48,474,968 bytes across 37 frames. 777 measured
and warmup rows. Sum six-run medians by frame, then by file.

|Build|Encode ms|Decode ms|Encode wins vs 1765|Decode wins vs 1765|
|---|---:|---:|---:|---:|
|1765|117.207|42.165|–|–|
|1803|117.459|42.363|17 / 36|18 / 36|
|1804|116.996|42.377|18 / 36|10 / 36|

Keep 1765. This sample tests binaries and drivers only. It cannot
establish results for other file types.

## Build a complete token from length contributions

[duet.hpp](duet.hpp) packs a 64-bit word in the exact little-endian
layout consumed by the next stage. The low 32 bits hold both length
residuals. The upper bytes hold the gap, match and distance symbols
and the total bit count. Adding the shifted distance descriptor
updates the last two bytes together. A long residual still appends
its high word to the separate overflow tape.

[1810](results/1810.csv) adds all 65,536 pairs of short length
indices to the synthetic checks in 1801. Run 14 modes. Mode 1 adds
two separate 256-entry contributions, shifting the match bits by
the gap width. Mode 2 constructs both codes directly for the two
zero-width ranges. Modes 3–6 precompute both fields together. Mode
8 forms the rank before packing the descriptor and uses the full
length calculation. Modes 9–14 use that distance path with 1–6.
The same controls and both command totals are checked again.

[1811](results/1811.csv) uses the same in-parser test as 1802. The
last screen index 7 selects method 8. [1812](results/1812.csv)
counts fast-path hits and changes between fast and exceptional cases
on the isolated replay, resetting transitions at section boundaries.
The last column pair shows total encoder ms on CPU 0 with Slot
instrumentation. Each cell lists easy / medium.

|Mode|Replay ms|Hits %|Changes per 100 commands|Full ms|
|---|---:|---:|---:|---:|
|0|73.538 / 150.659|–|–|557.475 / 1469.064|
|1 separate|69.397 / 145.398|99.092 / 99.831|1.652 / 0.290|574.983 / 1473.712|
|2 direct|103.230 / 186.220|65.468 / 80.221|41.724 / 26.083|576.711 / 1476.818|
|3 grid 16 × 32|94.631 / 169.298|75.219 / 86.631|34.556 / 18.737|568.936 / 1482.132|
|4 grid 16 × 64|82.818 / 165.636|86.508 / 89.263|22.124 / 15.208|573.778 / 1490.990|
|5 grid 32 × 64|80.720 / 146.352|87.155 / 95.684|21.053 / 7.167|571.495 / 1473.616|
|6 grid 32 × 128|70.026 / 142.843|95.632 / 96.634|7.688 / 5.672|568.583 / 1475.002|
|8 rank first|83.491 / 191.283|–|–|576.061 / 1501.915|

The 32 KiB grid improves isolated medium time by 5.19%. With Slot
it costs 0.40% on medium and 1.99% on easy. All seven alternatives
consume more total cycles on both inputs. Frequent path changes
coincide with slower isolated replay for the small grids. We have no
hardware branch or cache miss counters to establish a cause. Stop
this family before uninstrumented trials.

## A different representation for sequences of commands

[1813](results/1813.csv) extracts actual 1765 rank triples with the
independent table reader, after byte verification of every restored
frame. [duet-runs.hpp](duet-runs.hpp) writes a full replacement command
section. Counts from 0xc000 upwards in the original two-byte count
field are unused since at most 43,690 commands fit in one block.
Use that range to signal the experiment. Counts of 16,383 or more
use two extra bytes. Each ordinary command uses seven bits for the
small gap, length and rank cases, with unsigned varint extensions.
The high bit selects a run of two or more previous triples. Two bits
select stride 1, 2, 4 or 8. Extend lengths from 33 with a varint.
Overlapping copies are legal. Repeat ranks verbatim so that distance
history evolves exactly as in the original command stream.

Mode 0 only writes ordinary commands. Mode 1 allows stride one.
Mode 4 allows all four strides. Check each decoded triple against the
original, reject each shortened stream and test overlapping copies,
malformed packets, truncated extensions and count boundaries. The
original decoder verifies the original frames. Only the command
stream was transcoded. There is no new whole-frame reader or writer.

|Class|Period choices|Control B|Replacement B|Commands copied|Smaller sections|Savings if selected B|
|---|---:|---:|---:|---:|---:|---:|
|Easy|0|39,656,313|61,403,278|0|297 / 5,194|11,255|
|Easy|1|39,656,313|61,356,681|33,493|300|11,803|
|Easy|4|39,656,313|61,110,799|166,186|310|24,063|
|Medium|0|76,068,771|120,996,806|0|33 / 6,273|1,036|
|Medium|1|76,068,771|118,719,475|1,108,515|80|15,296|
|Medium|4|76,068,771|117,266,008|1,966,177|102|26,386|

Always trying four strides took 271.591 / 642.894 ms to encode
extracted triples compared with 115.228 / 278.817 ms without runs.
One timed pass per section in rotated order, excluding extraction,
verification and the normal encoder. Even selecting only winners saves
50,449 bytes (0.0034% of total output). Do not add this search.

Freeze a cheaper test after 1813. For 1–32 commands, omit the entropy
tables and write ordinary tokens. Keep all larger sections untouched.
All 309 eligible sections shrink by a combined 12,013 bytes. Four
strides save only 44 more bytes on the same subset.

[1814](results/1814.csv) checks this rule on 270 distinct files
from six existing panels, separate from the four development classes.
Verify all input hashes before and after. Verify all 294 original
frames, match sizes against the previous panel runs, and compare
19,856,372 triples in 3,788 nonempty sections. The 40 sections
meeting the frozen rule all shrink, by 1,540 bytes together on
126,606,783 original packed bytes. Allowing runs adds 33 bytes
of savings. This does not justify a new format on its own. The sample
is independent of the cutoff search but has been used in prior work.

The next useful test is whether avoiding setup of the seven entropy
models on small sections saves measurable cycles. First count the
cycles spent on those 309 sections. Drop the special case if the
available savings are negligible. Keep the search for large gains
focused on reducing probes and dependencies in the parser.

## Reproduction and checkpoint

Use the matching numbered snapshots under AST Bench/research1075
and the existing build dependencies described in [Route](route.md).
Keep the local research DLLs next to the drivers. The scripts in the
snapshots contain the exact compiler options and local paths. Use
br<ID>.cmd for DLLs 1802–1804 and 1811. Copy duo<ID>/duo.dll to
duo<ID>.dll in scratch. Use lab<ID>.cmd for each driver. Run
rank<ID>.exe unless specified below. Redirect output to results/<ID>.csv,
except for the batch log. Run Python validators from the current
research tree with that CSV as the argument. Keep earlier reference
CSVs beside the new ones.

* 1801, 1810 and 1812 take Baseline then duo1489.dll. Use relay-check.py.
* 1802 and 1811 take Baseline, duo1765.dll, then their own DLL. Use
  route-screen.py. For 1803 and 1804 use the same argument pattern
  with stride-check.py.
* 1805 takes the DLLs 1765, 1803 and 1804 in that order. For 1806
  run mem1806.exe with Baseline, DLL path, numeric ID, worker count.
  Use the same order for one worker then twenty, appending to the
  header from 1491. Run stride-check.py for both.
* 1807 and 1808 take Baseline then those same three DLLs. Redirect
  batch1807.exe to 1807.raw. Pass the raw path as the second argument
  to stride-batch.py. Use ticket-check.py for 1808.
* 1809 runs hold1809.exe with the same DLLs followed by the files
  in hold1809.csv. Verify the manifest hashes and use finish-proof.py.
  Run relay-evidence.py with the two CSV paths for 1808 and 1809
  to reproduce wins, median relative changes and ratios of sums.
* 1813 takes Baseline and duo1765.dll. Run duet-runs.py. 1814 takes
  duo1765.dll then the files in manifests 1524, 1700, 1607, 1717,
  1740 and 1809 in order. Run duet-panel.py. Rows with periods 99
  close each frame and carry the section count, command count,
  original bytes, packed bytes and internal tag.
* Recheck [coverage](route.md) with route-ledger.py on 1776 and 1777.
  All measured full candidate packets in 1803 and 1804 are unchanged.
  The 1765 DLL SHA-256 is
  `4553257E687B8958EA70F40CEB3F3EC52F77EBB0AA4A9DEADD8011BE3657C1C5`.

No new Silesia, desktop, competitor, shipping or installer results.
