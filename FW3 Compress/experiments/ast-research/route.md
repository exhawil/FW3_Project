# Local match state and coverage of the 1765 writer

1763–1779. Core i7-12700H, Windows x64, Clang with Alder Lake tuning.
Same fixed four 610,000,000-byte RAM classes and [framing](stride.md).
All file reads precede the clocks. The harness provides packet boundaries.
Sizes include every emitted byte, including the maps, headers, digest and
literal dictionaries. Archive indexes and disk I/O are outside this test.
No changes to shipping code, desktop runs, competitors or Silesia.

## How much is implemented by FW3?

[1776](results/1776.csv) inventories compressed fields. [1777](results/1777.csv)
reconstructs the input ledger with a separate command table reader.
Both runs use the 1765 DLL, restore every packet and compare all original
bytes. Assign each byte immediately before inverse transforms exactly
once. Count FW3 matches, coded literals and sparse copies. Exclude raw
blocks, stored literals and sparse gaps from the coded denominator.
Standard includes standard-coded literals and matches, and RLE.

|Class|FW3 matches|FW3 literals|Sparse copies|Direct|Standard|FW3 / all|FW3 / coded|
|---|---:|---:|---:|---:|---:|---:|---:|
|Easy|592,544,433|14,135,103|0|73,348|3,247,116|99.46%|99.47%|
|Medium|424,701,580|178,106,990|0|6,814,213|377,217|98.82%|99.94%|
|Hard|0|0|13,864,852|590,920,581|5,214,567|2.27%|72.67%|
|Random|0|0|0|610,000,000|0|0%|undefined|
|All|1,017,246,013|192,242,093|13,864,852|1,207,808,142|8,838,900|50.14%|99.28%|

48,061,252 private commands. 1,223,352,958 of 1,232,191,858
non-direct bytes use FW3. Versus [1709](phrase.md), 358,787 medium
bytes moved from direct to coded literals. All match totals agree.
The output has 115,725,084 command bytes, 159,143,792 FW3 literal,
dictionary and sparse record bytes, 3,106,334 standard coded bytes,
1,207,808,142 direct bytes and 51,563 framing bytes. This gives FW3
98.88% of coded output and 18.50% of all 1,485,834,915 bytes.

FW3 implements Slot matching, the command alphabet and rank model,
two-lane tANS, Wide Huffman literals with sampled phrases and copy paths.
LZ, ANS and Huffman are established techniques. Zstd still provides
context, window and block infrastructure, primitives and standard
coding paths. The percentages quantify data coverage only. They do
not measure invention, code ownership, CPU time or savings. Compare
[release 1064](short.md) separately using reference and search routing.

## Where time goes

[1763](results/1763.csv) clocks the 1758 path. Each cell is a median
over three single or six 20-worker runs after warmup. Slot covers
search, fused token generation and literal copies. Command covers
model setup and reverse emission. Compact includes phrase learning,
compaction and literal coding. Percentages use the sum of worker
elapsed times, which includes preemption. Last column measures the
last finish minus the median finish across workers.

|Class|Workers|Wall ms|Sum ms|Slot|Command|Compact|Tail ms|
|---|---:|---:|---:|---:|---:|---:|---:|
|Easy|1|598.377|598.003|72.69%|15.12%|5.30%|0|
|Easy|20|68.142|1254.244|70.23%|15.05%|5.40%|3.93|
|Medium|1|1482.848|1482.248|66.28%|11.07%|15.72%|0|
|Medium|20|179.506|3451.233|65.84%|11.04%|15.10%|5.86|

Single-worker table setup and stream emission account for 4.23%
and 10.81% of easy, 2.05% and 8.96% of medium, within Command.
Literal coding within Compact accounts for 3.47% and 13.56%.
These clocks include discarded attempts. The writer visits both full
610 MB classes and builds 15,618,623 and 32,442,839 commands before
fallback. Use uninstrumented builds for speed comparisons.

## Test the state lifetime and table addressing independently

[1764](results/1764.csv) rotates eight specializations inside one DLL
on CPU 0 for three passes, reversing the second pass, without a separate
warmup. All 7,008 trials reproduce 1758 byte for byte and restore.
Bit 1 keeps recent distances, cursors and array pointers in local state,
committing once at block end. Bit 2 caches the literal pointer locally.
Bit 4 postpones a token until the next hash reads, draining it before
an immediate chain or block end. Median summed encode milliseconds follow.

|Class|0|1|2|3|4|5|6|7|
|---|---:|---:|---:|---:|---:|---:|---:|---:|
|Easy|573.874|555.719|571.042|552.884|556.506|570.609|557.492|574.425|
|Medium|1476.871|1446.383|1454.879|1447.863|1452.341|1486.215|1451.216|1495.290|

Mode 3 cuts Slot from 423.937 to 405.710 ms and 990.962 to
965.155 ms. It minimizes combined time and cycles. Delaying tokens
helps alone but loses in combination with local state. Keep mode 3
in 1765. In 1766 additionally embed the row in the match and distance
symbols after counting. Flatten six tables into 256 rates and six
256-cell transition rows with biased starts. This removes row
selection during emission but adds work while creating tokens.

[1765](results/1765.csv) and [1766](results/1766.csv) each reproduce
all 584 packets of 1758, cross-read and reject 1,156 negative probes.
[1767](results/1767.csv) passes 714 guarded cases across the three
engines, including 453 with private tags and 71 zero returns.
[1769](results/1769.csv) measures medium process peak working set
including buffers. One worker uses 604.42 / 604.41 / 604.41 MiB
and twenty use 882.45 / 881.83 / 881.86 MiB.

[1768](results/1768.csv) compares 1758, 1765, 1766 in rotating order.
One warmup, three single or six parallel rounds, 9,636 frame restores.
Values are median pack / restore milliseconds. The final column uses
the median of paired time changes for 1765 vs 1758.

|Class|Workers|1758|1765|1766|Pack change|
|---|---:|---:|---:|---:|---:|
|Easy|1|588.045 / 210.207|576.815 / 214.348|609.716 / 219.823|−3.51%|
|Easy|20|67.719 / 35.691|63.612 / 35.686|66.091 / 35.746|−3.37%|
|Medium|1|1505.885 / 550.245|1452.099 / 549.280|1525.282 / 549.482|−1.81%|
|Medium|20|181.828 / 67.896|178.755 / 66.171|181.556 / 66.397|−0.97%|

[1770](results/1770.csv) rotates all six orders per frame on CPU 0
after warmup. Across six passes 1765 cuts encode cycles by 2.60%
and 1.86% vs 1758. 1766 adds 3.01% and 2.25% vs 1765, losing every
pass. Reject flat addressing. No reliable decode time win vs 1758.

[1771](results/1771.csv)–[1775](results/1775.csv) reuse the five
previous file panels in order, with SHA-256 before and after. No
new holdout claim. Sums of per-frame medians after warmup, ms.

|Panel|Frames|1758|1765|1766|
|---|---:|---:|---:|---:|
|1524|61|204.021 / 69.540|200.464 / 68.912|204.212 / 69.404|
|1700|55|233.250 / 83.675|228.836 / 82.984|233.489 / 83.711|
|1607|51|34.587 / 11.075|33.952 / 11.055|34.884 / 11.128|
|1717|44|88.764 / 30.939|87.138 / 30.719|88.693 / 31.042|
|1740|46|162.608 / 54.894|161.147 / 54.988|163.039 / 54.725|

Across 257 frames 1765 reduces summed encode time by 1.62% and
decode time by 0.59%. Panel 1740 decode rises by 0.094 ms.

## Check against 1709

[1778](results/1778.csv) uses the same frame rotation as 1770 with
1709, 1758, 1765. Against 1709, 1765 reduces summed encode time by
3.58% on easy and 2.16% on medium, decode by 0.98% and 1.72%.
All six paired passes favor 1765 in each comparison. Encode cycle
reductions are 2.95% and 2.23%. Output drops by 307,345 bytes
from 1,486,142,260 to 1,485,834,915 across all classes.

[1779](results/1779.csv) repeats the 1768 batch design with these
three engines. Median pack / restore ms, followed by median paired
time changes for 1765 vs 1709. The paired statistic can differ from
the ratio of the two medians.

|Class|Workers|1709|1758|1765|Pack / restore change|
|---|---:|---:|---:|---:|---:|
|Easy|1|592.467 / 217.858|600.834 / 217.304|572.206 / 216.281|−4.14% / −0.72%|
|Easy|20|66.151 / 35.839|67.390 / 35.905|64.850 / 35.744|−1.84% / −0.01%|
|Medium|1|1512.172 / 557.634|1583.334 / 556.070|1459.303 / 539.325|−1.98% / −0.52%|
|Medium|20|186.341 / 67.602|184.195 / 67.116|183.317 / 68.068|−1.17% / +2.79%|

Keep 1765 for further research. Parallel encode wins four of six
rounds against 1709 on both classes. Medium parallel restore only
wins two of six. The direction vs 1758 also changes between 1768
and 1779. Preserve both controls. Check restore worker tails and
contention before claiming a parallel improvement. Do not extrapolate
to the frozen desktop benchmark.

## Reproduction

Follow [run.md](run.md). Use AST Bench/research1075/<ID> snapshots
with the matching br<ID>.cmd for DLLs and lab<ID>.cmd for drivers.
For the exact pre-flat 1764 source, take cmd-state.hpp, ticket.hpp
and cmd-weave.hpp from 1763. The 1764 archive includes subsequent
edits to these headers with the flat experiment disabled. Keep the
original executables as controls. Candidate DLL SHA-256 follows.

* 1765 4553257E687B8958EA70F40CEB3F3EC52F77EBB0AA4A9DEADD8011BE3657C1C5
* 1766 5EBF7707AD41427BB3FA5560F13A4629006094608C72AF412D34595E582ED1C1

Use rank<ID>.exe unless specified. Save stdout to results/<ID>.csv
and give that path to each validator. For raw logs give the .raw
file as the validator's second argument to create the CSV.

* 1763–1766 take Baseline, 1758 DLL, then their own DLL.
  Use route-check.py with raw log for 1763, route-screen.py for
  1764, stride-check.py for 1765–1766.
* 1767–1775 use DLLs 1758, 1765, 1766 in order. 1767 takes only
  the DLLs, validated by stride-check.py. 1769 runs mem1769.exe
  separately for each DLL with Baseline, DLL, ID and worker count,
  one then twenty, appending to the 1491 header. Use stride-check.py.
* 1771–1775 take the same DLLs then the manifest files in order,
  using hold<ID>.exe and stride-panel.py. Verify file hashes.
* 1776–1777 take Baseline and 1765 DLL. Validate both with
  route-ledger.py in numerical order.
* 1778–1779 take Baseline then DLLs 1709, 1758, 1765. For 1770 and
  1768 also prepend Baseline to their DLL order above. Use
  ticket-check.py for 1770 and 1778. Mode 3 compares last to middle.
  Use batch<ID>.exe and stride-batch.py with raw logs for 1768 and 1779.
