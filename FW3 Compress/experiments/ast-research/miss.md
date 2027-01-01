# What a failed probe contributes

Local i7-12700H, Windows x64, Clang with Alder Lake tuning. All
comparisons here use [1818](scout.md) as the control, the same four
610,000,000-byte classes and externally delimited 4 MiB frames.
The frames include their own maps, tables and checksums. File system
times and archive indexes are outside the measurement.

## Coverage and provenance

[1832](results/1832.csv) follows the regular six-byte search and
normalized search in the 1818 loop. The initial cross-check with the
[1815 probe ledger](results/1815.csv) failed on easy frame 12.
Inspecting the branches showed that the 420 text policy used the
original loop. The 110 excluded frames account for 17,633,742 of
21,754,828 easy probe pairs. Keep the incomplete audit to establish
which routes 1818 actually changed. It covers every medium frame.

[1833](results/1833.csv) also splits the first attempt from later
attempts on text. Keep both seven-byte key checks, stride two and
all four original additional writes after a hit. Count a verified
seven-byte prefix once and extend forward from its end. Repeat
matches still start with four verified bytes. The decoder sees exactly
the 1818 packets. Confirm all 292 frames against 1815 for probe,
repeat, match and backtracking totals and check every other policy
row against 1832. Cross-decode the two packets per frame.

[miss-audit.hpp](miss-audit.hpp) records the producer of a table
entry at its source position. Mark the left and right writes of
each failed probe separately. Charge a later selected table match
to the write it actually read, before backtracking. Count the original
failed pair only once if both sides are used. Count ordinary hit
origins and additional writes separately. Repeats do not consume
table entries. Reset provenance at each frame. This is an offline
ledger and adds no scratch space to the timed builds.

|Quantity|Easy|Medium|
|---|---:|---:|
|Probe pairs|21,754,828|94,334,835|
|Misses|6,771,422|62,866,074|
|Misses with both tags different|6,756,751|62,681,721|
|Misses supplying a later match|1,294,226|5,496,911|
|Fraction supplying a later match|19.11%|8.74%|
|Later uses of left writes|878,074|3,015,901|
|Later uses of right writes|461,435|2,703,696|
|Bytes in the later matches|45,075,703|68,697,984|

These match lengths include left extension. They cannot quantify the
net loss from omitting a write, because some matches could be replaced
by earlier copies and a different parse changes future probes. Even
after 64–127 literals 5.28% of the medium misses supply a later
match. After 256 or more literals the share is 1.34%.

## Can a common negative result be cheaper?

[1834](results/1834.csv) compares eight choices in one DLL. The
initial and continuing attempts have separate paths, unlike [the
earlier packed probe study](verification.md). Rotate the starting
method, reverse the middle pass and compare the exact packet to 1818
on every trial. Verify all 7,008 restores. CPU 0, elapsed ms and
millions of thread cycles. Use medians of three pass sums.

|Method|Easy Slot|Medium Slot|Easy encode|Medium encode|Easy cycles|Medium cycles|
|---|---:|---:|---:|---:|---:|---:|
|0 original 1818|409.657|924.316|562.520|1414.116|1485.672|3752.196|
|1 include text|398.336|923.353|548.257|1414.762|1463.708|3748.661|
|2 reject both tags after repeat on continuation|402.826|936.298|552.879|1426.628|1462.431|3779.449|
|3 combine with repeat on continuation|399.325|953.713|548.951|1441.458|1460.375|3838.203|
|4 combine on every probe|399.510|996.629|550.870|1482.187|1460.943|3949.675|
|5 combine on non-text continuation|395.599|952.403|544.715|1441.039|1453.494|3831.968|
|6 reuse input word on continuation|400.574|929.714|550.512|1418.144|1465.974|3767.677|
|7 reuse and reject both tags|396.354|931.486|546.965|1418.493|1454.488|3768.797|

All nonzero methods include the new text path. Every alternative
keeps the table writes. A matching tag must still pass the original
source or full key comparison. Requiring the recent-distance test
and both tags to resolve before taking the common exit can lengthen
the dependency chain. Mode 4 takes 5.28% more cycles on medium.
There is no direct hardware stall measurement. Choose 1 to isolate
the text change and 7 to test the combined rejection with input
reuse. Keep them separate in uninstrumented binaries.

## Safety and memory

[1835](results/1835.csv) corresponds to mode 1 and
[1836](results/1836.csv) to mode 7. Both produce exactly the same
1,485,834,915 bytes as 1818 on 584 frames. Each candidate rejects
1,156 malformed packets and cross-restores in both directions.
[1837](results/1837.csv) checks 714 guarded buffer cases with 71
capacity refusals. [1838](results/1838.csv) measures each binary in
a fresh process with all medium input resident. The one-worker peak
working sets are 604.418, 604.418 and 604.402 MiB for 1818, 1835 and
1836. On 20 workers the figures are 882.312, 881.895 and 881.777 MiB.

## Uninstrumented trials

[1839](results/1839.csv) runs the FIFO batch with 1818, 1835 and 1836.
One warmup and three single or six parallel rotated passes, 9,636
byte-checked restores. Cells are median encode / decode ms. The last
two columns use medians of same-trial encode time changes against 1818.

|Class and workers|1818|1835|1836|1835 change|1836 change|
|---|---:|---:|---:|---:|---:|
|Easy 1|583.129 / 211.097|559.194 / 212.789|558.595 / 210.344|−3.43%|−3.95%|
|Medium 1|1429.005 / 541.496|1432.833 / 564.760|1452.442 / 548.786|+0.27%|+1.64%|
|Easy 20|64.432 / 36.433|63.799 / 36.782|64.237 / 36.526|−1.03%|−0.85%|
|Medium 20|180.805 / 66.712|178.864 / 66.062|178.668 / 66.486|−0.84%|−1.00%|

The 20-worker changes are smaller than the control spread in the
previous [1830 experiment](scout.md). Even six wins against 1818 for
the 1836 medium encoder provide limited evidence for this small
difference. Do not extrapolate these results to the desktop.

[1840](results/1840.csv) and [1848](results/1848.csv) rotate all six
orders inside each frame on a performance core and an efficiency core
respectively. Each comparison warms once and checks all 6,132 packet
and restore pairs. The table reports the median of paired changes
of pass sums. Negative is faster.

|CPU|Class|Build|Encode|Encode cycles|Decode|Decode cycles|
|---|---|---|---:|---:|---:|---:|
|P 0|Easy|1835|−2.47%|−2.09%|+0.30%|+0.34%|
|P 0|Easy|1836|−1.55%|−1.40%|+0.13%|+0.17%|
|P 0|Medium|1835|−0.38%|−0.03%|+0.67%|+0.61%|
|P 0|Medium|1836|+0.59%|+0.64%|+0.59%|+0.44%|
|E 12|Easy|1835|−2.74%|+0.29%|+2.62%|−0.25%|
|E 12|Easy|1836|−4.09%|−2.64%|+0.45%|−0.25%|
|E 12|Medium|1835|+2.31%|+1.47%|+3.10%|−0.10%|
|E 12|Medium|1836|−2.28%|−3.33%|−2.75%|−0.17%|

The E-core wall times vary strongly. Use the cycle measurements and
the sum of per-frame medians as additional checks. Group frames by
the actual policy in 1833, never by extension. On P, 1835 cuts the sum
of text frame median encode times by 2.61% and wins 106/110 frames.
On the 36 other easy frames it costs 0.17%. On E, 1836 cuts the text
sum by 3.49% and wins 109/110. For medium encode cycles on E, 1836
wins every one of the 52 regular and 94 normalized frames. The same
binary wins only 5 and 19 of those frames on P. The timings alone
cannot explain this microarchitecture dependence.

## File checks

[1841](results/1841.csv) selects 31 new files using the existing
[manifest](results/hold1841.csv) protocol. All 24 DLLs and 7 drivers
restore correctly. A total of 30,461,120 raw bytes and 11,694,936
compressed bytes across 32 frames. The available fresh files using
this protocol cannot establish a result for text.

[1842](results/1842.csv) through [1846](results/1846.csv) reuse
previous panels. Check input hashes before and after. Sum six-trial
frame medians, excluding warmup. Times are encode / decode in ms.

|Panel|Frames|1818|1835|1836|
|---|---:|---:|---:|---:|
|1841|32|70.897 / 25.896|71.217 / 26.169|75.475 / 25.898|
|1524|61|195.920 / 69.465|195.188 / 69.999|196.513 / 70.203|
|1700|55|222.205 / 84.006|225.392 / 84.093|224.999 / 84.257|
|1607|51|33.849 / 11.078|32.968 / 11.120|33.634 / 11.085|
|1717|44|86.238 / 31.145|85.697 / 31.254|86.316 / 31.301|
|1740|46|155.900 / 54.430|155.402 / 54.854|155.840 / 54.636|
|265 files|289|765.010 / 276.021|765.864 / 277.488|772.778 / 277.379|

The six panels show no general speedup. Compared to 1818, 1835 adds
0.11% encode time and 0.53% decode time. 1836 adds 1.02% and 0.49%.
[1847](results/1847.csv) checks 1,232 additional cases with protected
pages and read-only input, including 1,066 private command packets.

[1850](results/1850.csv) uses [94 newly selected files](results/hold1850.csv)
from installed SDKs and documentation. Exclude earlier hold hashes.
There are 33 headers, 24 IDL files, 31 XML files and 6 HTML files.
The JavaScript search contributed no eligible new file. The corpus
is 18,114,162 bytes and all three builds produce 3,325,349 bytes.
Use 1833 to identify the actual route separately from timing and
verify its packet against 1818 too. One warmup, six permutations on CPU
0 with packet and restoration checks. Sums of per-file medians follow.

|Route|Files|1818 encode ms|1835 encode ms|1836 encode ms|1835 change|1836 change|
|---|---:|---:|---:|---:|---:|---:|
|Text|85|24.921|24.212|24.304|−2.84%|−2.48%|
|Regular|9|7.250|7.292|7.402|+0.59%|+2.10%|
|All|94|32.170|31.505|31.706|−2.07%|−1.44%|

The 1835 text path wins on elapsed time in 69/85 cases and on
cycles in 71/85. The tiny difference in total decode time is
9.265 ms vs 9.271 and 9.257 ms. The sample does not prove a general
speedup.

## Changing the first continuation position

[1849](results/1849.csv) changes only the first advance after a
failed initial probe on the normalized path. Keep every subsequent
step unchanged. This separates the initial gap from the long-run
stride changes in [1180](worker-cost.md). The history-dependent
options update the next initial step on a match, including a chained
match. There are no filename checks or user settings.

Verify three rotated passes per medium frame with identical trial
packets across passes. Compare mode 0 against 1835 and confirm that
all 52 regular frames keep their original packets. Check the output
with the new decoder every time and also with 1835 on the first
pass of each variant. The first build had a declaration order error
and produced no measurements. Results below are sums of per-frame
medians for the 94 affected frames including all emitted headers.

|Mode and advance|Δ bytes|Smaller / larger|Δ commands|Slot ms|Encode ms|M cycles|Decode ms|
|---|---:|---:|---:|---:|---:|---:|---:|
|0 fixed 3|0|0 / 0|0|561.047|891.798|2376.974|346.593|
|1 fixed 2|−851,451|88 / 6|339,669|577.076|907.208|2416.876|348.020|
|2 fixed 4|1,142,736|1 / 93|−499,454|556.030|889.001|2365.609|346.626|
|3 zero gap 2, else 4|677,473|0 / 94|−310,422|557.057|889.031|2368.410|346.122|
|4 nonzero gap 2, else 4|−130,947|61 / 33|137,079|567.957|899.188|2398.569|347.747|
|5 length ≥12 takes 2, else 4|617,791|1 / 93|−364,024|557.731|887.854|2369.249|345.896|
|6 distance <32768 takes 2, else 4|71,781|40 / 54|89,459|571.391|901.977|2399.369|347.020|
|7 previous literal gap <4 takes 2, <24 takes 3, else 4|−309,118|86 / 8|99,335|564.593|894.160|2380.225|346.925|

Relative to 230,048,698 bytes for the whole medium class, advancing
two bytes saves 0.370% and adds 1.73% to encode time on changed
frames. Mode 7 saves 0.134% for 0.26% more time and 0.14% more
cycles. The additional commands cost time even when shorter gaps
improve size. Modes 3–7 start with the original advance of three.

[1852](results/1852.csv) replays these two choices and mode 0 on
the same 265 files as 1841–1846. These files were outside the
advance selection screen but have been studied previously. Run one
warmup and all six orders on CPU 0. All 6,069 packets restore through
1835. Check warmup packets with 1849 too. Require byte identity to
each mode's warmup on every pass and to 1835 for mode 0. The timings
sum per-frame medians, excluding warmups.

|Frames|Mode|Bytes|Smaller / larger|Encode ms|M cycles|
|---|---:|---:|---:|---:|---:|
|All 289|0|119,471,605|0 / 0|763.765|2045.923|
|All 289|1|119,219,387|110 / 1|767.831|2056.241|
|All 289|7|119,365,122|97 / 14|764.745|2046.419|
|Changed 111|0|49,890,805|0 / 0|299.626|802.437|
|Changed 111|1|49,638,587|110 / 1|303.743|814.033|
|Changed 111|7|49,784,322|97 / 14|299.591|803.227|

Mode 1 saves 252,218 bytes but adds 1.37% encode time on affected
frames. Mode 7 saves 106,483 bytes with nearly flat time on affected
frames and 0.13% more time overall. Keep mode 7 for investigation.
Neither has established a simultaneous size and speed win.

## Worker selection

[1851](results/1851.csv) pins one worker per logical processor on
six P cores with SMT and eight E cores. Select the encoder before
starting work and restore with 1818 throughout. Check start and
end processor, core class and assigned encoder per frame. Load all
three DLLs before timing. This does not measure the memory cost of
a deployable implementation. Run a warmup then all six orders and
the reverse sequence. Check identical packets and 11,388 restores.

|Class|P / E encoder|Encode ms|Decode ms|Paired encode change (wins)|Paired cycle change (wins)|
|---|---|---:|---:|---:|---:|
|Easy|1818 / 1818|65.432|37.029|—|—|
|Easy|1835 / 1836|65.898|36.823|+0.012% (6/12)|−0.541% (9/12)|
|Easy|1818 / 1836|66.086|37.075|+0.378% (6/12)|+0.854% (4/12)|
|Medium|1818 / 1818|189.825|68.274|—|—|
|Medium|1835 / 1836|188.261|68.599|−1.379% (9/12)|−1.563% (12/12)|
|Medium|1818 / 1836|187.490|68.019|−1.322% (9/12)|−1.181% (12/12)|

Times are arm medians. Changes are medians of paired differences in
percent. Cycles sum across workers. The medium cycle result warrants
a pinned identical-control test and a single binary with two loops.
Earlier unpinned controls varied by 2.34–3.21%. Neither the earlier
spread nor the FIFO wall times establish a pinned noise floor.

## Current coverage

The [1765 representation audit](route.md) carries through 1818 to
1835 and 1836. All 584 frame identifiers, raw and packed lengths and
equality flags agree with the comparison chain. The FW3 paths account
for 1,223,352,958 bytes, or 50.14% of all input and 99.28% excluding
1,207,808,142 verbatim bytes. Standard methods reconstruct 8,838,900
bytes. This measures representation coverage before inverse transforms.
It excludes any claim about authorship, CPU cost or improvement over
other algorithms. Do not transfer it to modes 1 or 7 of 1849, the
shipping archive or Silesia.

## Reproduction

Use the numbered snapshots under AST Bench/research1075 and the
existing dependencies from [Route](route.md). Compile with br<ID>.cmd
for 1832–1836 and 1849 and copy the resulting duo.dll from its build
folder to duo<ID>.dll in scratch. Build the drivers with lab<ID>.cmd.
Use rank<ID>.exe unless noted and redirect stdout to results/<ID>.csv.

* 1832–1836 take Baseline then the 1818 and trial DLLs. The 1832
  audit excludes text. Run miss-audit.py on each audit CSV with
  the matching source version. The current script checks both
  layouts and compares overlapping counters exactly.
* 1837 and 1847 take DLLs 1818, 1835, 1836. 1838 runs mem1838.exe
  with Baseline, DLL path, numeric ID and worker count, appending to
  the 1491 header. Use those three IDs in order for 1 then 20.
* 1839, 1840 and 1848 prepend Baseline to those three DLLs. Run
  batch1839.exe to 1839.raw. Convert with stride-batch.py
  results/1839.csv 1839.raw. Save stderr separately for 1848.
* 1841–1846 run hold<ID>.exe with those three DLLs and the files
  from manifests 1841, 1524, 1700, 1607, 1717 and 1740 respectively.
  Check SHA-256 before and after. Use the saved manifests for replay.
* 1849 takes Baseline, 1835 and 1849 DLLs, with MISS_PHASE on the
  driver. 1850 takes 1833, 1818, 1835 and 1836 DLLs followed by
  files from hold1850.csv in order. Use MISS_HOLD for that driver.
  The initial file selection is in miss-hold.ps1.
* 1851 builds batch1851.exe with SCOUT_NULL and SCOUT_HYBRID.
  Supply Baseline and DLLs 1818, 1835 and 1836. Convert with
  miss-hybrid.py results/1851.csv 1851.raw.
* 1852 takes DLLs 1835 and 1849 followed by all files from the six
  manifests listed under 1841–1846, preserving order. Verify input
  hashes before and after. Use miss-replay.py results/1852.csv.
* Run miss-check.ps1 to compare CSV and DLL hashes against archived
  artifacts, validate individual results and print the grouped analysis.
  Pass an alternate snapshot root with the Archive parameter.

No production edits, new installer, desktop work or Silesia results.
