# Reading the command stream faster

1916–1927. Windows x64, i7-12700H, Clang with Alder Lake tuning.
The [1911](mix.md) control has the combined 64-byte comparison for
text and the 32-byte comparison for the other routes. No changes to
compression policy, frame syntax, I/O, installer, Silesia or desktop.
Use the four 610 MB development classes in RAM. Each 4 MiB frame
includes its maps, dictionaries and checksum. The harness supplies
frame boundaries. No disk or archive directory costs are timed.

## Locate decoder costs in 1911

[1916](results/1916.csv) instruments command loading, reading, rank
resolution and copying on CPU 0. One warmup and three measured pairs.
Sum per-frame medians, ms. Table and symbol time are part of read.
Total includes literal decoding, inverse transforms, integrity and
other work. These timers add overhead.

|Class|Total|Read|Tables|Symbols|Resolve + copy|
|---|---:|---:|---:|---:|---:|
|Easy|214.053|94.824|26.506|67.950|83.481|
|Medium|551.364|168.208|33.086|134.446|139.268|

[1917](results/1917.csv) captures all 11,467 private command sections
during restore. Independently resolve their ranks, then expand each
match one byte at a time to allow arbitrary overlap. Compare the
current executor with that reconstruction. The existing 32-byte
literal copy is issued even on an empty gap if bounds allow it.
12,076,790 of 15,618,575 easy gaps and 10,092,618 of 32,503,293
medium gaps are empty. The guarded fast path handles 14,934,354
and 32,129,669 commands respectively.

[1918](results/1918.csv) replays the captured commands through 17
executors in rotating order three times per section. Compare every
output to the bytewise reconstruction. Hot section times summed and
divided by three, ms. [burst-copy.hpp](burst-copy.hpp) uses bit 0
for checking two commands as a pair, bit 1 to omit the first copy
on empty gaps, bit 2 for 16-byte literal loads, bit 3 for forcing
long copies to the scalar path. Representative outcomes follow.

|Mode|Easy|Medium|
|---|---:|---:|
|99 original|75.546|126.705|
|0 alternative loop|77.519|124.675|
|1 paired|78.980|132.435|
|2 skip empty|93.993|178.062|
|4 narrow gaps|75.577|140.483|
|8 short only|87.846|146.038|

The skip adds a data-dependent branch even when both memory ranges
are safe. Pairing increases the chance that an exception diverts two
commands to the slow loop. Neither improves the measured tradeoff.
The copy experiments stay outside the DLL.

## Move width calculation into the table

[1919](results/1919.csv) parses each actual command section with the
independent Windows table reader and compares six Pulse specializations
with all 48,121,868 triples. Rotate order over six passes per section.
An initial harness compared entire BudgetCommand records, including
unrelated parser state and padding. The first mismatch had equal
literal length, match length and rank. Discard that attempt. The
corrected test compares exactly three 32-bit fields per command.

[cmd-pulse.hpp](cmd-pulse.hpp) packs the transition width in byte 0
and the transition plus bypass width in byte 1 of the length and
distance entries. The next gap contributes its transition to both
sums. The previous gap contributes its bypass width separately
from byte 7. The gap value fits in 24 bits. The three transitions
sum to at most 24 bits, and the total with bypass fields fits in
a byte. Neither addition carries into another field. A separate
2 KiB constant table maps each legal frequency plus rank (1 to 511)
to a base and transition count. This removes repeated width arithmetic
from table construction. No extra bytes are written to disk.

|Mode|Change|Easy ms|Medium ms|
|---|---|---:|---:|
|0|1911|88.516|170.946|
|1|Pack widths|83.058|160.960|
|2|Look up rates|87.428|167.703|
|3|Both|81.237|153.767|
|5|Pack and add gap before extraction|87.783|168.843|
|7|Mode 5 plus lookup|85.963|167.299|

Mode 3 reduces command read time by 8.22% and 10.05% in this
isolated comparison. Use CMD_PULSE=104358020 in 1920. Compare the
full DLLs separately.

## Whole-frame comparison

[1920](results/1920.csv) and 1911 reproduce the same 584 packets
(1,485,577,655 bytes), read one another's output and reject 1,156
malformed probes. [1921](results/1921.csv) uses one warmup and four
alternating rounds on CPU 0 or six on twenty automatically placed
FIFO workers. Check all 7,008 restores. Times are independent medians,
deltas are medians of paired time changes. Positive means slower.

|Class|Workers|1911 decode ms|1920 decode ms|Time Δ|Cycle Δ|Encode time Δ|
|---|---:|---:|---:|---:|---:|---:|
|Easy|1|234.350|234.365|+1.89%|−0.10%|−0.24%|
|Easy|20|38.405|38.035|−0.92%|+0.15%|+0.46%|
|Medium|1|601.992|618.105|+2.42%|+0.71%|+0.54%|
|Medium|20|70.880|72.641|+1.54%|+1.16%|−1.32%|

[1922](results/1922.csv) matches output and refusals on all 714
guarded buffers. [1923](results/1923.csv) process peak working set
on medium including the harness rises from 604.406 to 604.418 MiB on
one worker and from 881.297 to 881.344 MiB on twenty, one run each.

[1924](results/1924.csv) uses protected pages at both ends of the
command buffer. Verify 768 sections, 3,834 rejection cases and 6,128
single-bit mutations with the independent reader. Mutations must
agree in rejection or decoded triples. Some mutations are valid
streams. Verify 171 whole frames and reject all 393 bad digest,
tag and truncation probes on the 131 private frames.

[1925](results/1925.csv) checks [96 files](results/hold1925.csv),
32 each of DLL, library and header, 21,955,667 bytes. No exact
SHA-256 overlap with previous hold manifests. Related toolchain
files can recur. One warmup and six alternating passes per file.
Both produce 7,007,916 bytes. Sum of per-file median decode times
moves from 17.819 to 17.799 ms. Encode moves from 49.568 to 50.154
ms. The isolated reader improvement is insufficient to adopt 1920.

## Isolate only the reader with the writer out of the loop

[1926](results/1926.csv) has four non-inlined reader functions in
one DLL. The default reader reproduces 1911. [1927](results/1927.csv)
prepares each compressed frame with 1911 outside the timers. Reuse
the same buffers and the same worker context for all four arms.
Select the function on each worker before timing the batch. Run
one warmup then four balanced orders followed by those orders in
reverse sequence. Verify all 21,024 restores against the full
original input and verify the compressed buffers after each worker
configuration. Modes 0, 1, 2 and 3 are recorded as 19260–19263.

|Class|Workers|Original ms|Packed ms|Lookup ms|Both ms|Both time Δ|Both cycle Δ|
|---|---:|---:|---:|---:|---:|---:|---:|
|Easy|1|246.362|239.278|237.125|229.221|−7.67%|−3.80%|
|Easy|20|38.677|38.542|38.186|38.270|−0.71%|+1.20%|
|Medium|1|610.221|600.897|599.722|600.663|−0.46%|−1.55%|
|Medium|20|70.372|69.518|70.584|69.075|−0.81%|+0.01%|

Easy single-worker mode 3 wins seven of eight time pairs and eight
of eight cycle pairs. Medium single-worker mode 1 has the largest
median paired time reduction (2.39%), with five wins. Parallel cycle
counts do not support a broad improvement. This design changes both
code placement and the workload preceding each restore. It cannot
identify which explains the divergence from 1921. Preserve 1911
as the control and 1920 and 1926 as candidates. Next compare one
non-inlined reader per DLL in a restore-only run with the writer
frozen. Retain a separate end-to-end check before any promotion.

## Replay

Use the numeric snapshots in Documents/FW3 Data/FW3 Compress/AST
Bench/research1075 and the adjacent fixed Baseline. Driver inputs
below list DLLs by number. Record stdout to results/<ID>.csv except
for the batches, which first write <ID>.raw.

* 1916 uses rank1609.exe with Baseline, 1911 and 1916. 1917 and
  1918 use rank<ID>.exe with the same arguments. 1919 runs
  rank1919.exe with Baseline and 1911 alongside budget-reader.dll.
* 1920 and 1926 run rank1835.exe with Baseline, 1911 and the trial.
  1926 defaults to the original reader for that check. 1921 and
  1927 run batch<ID>.exe with Baseline, 1911 and the preceding DLL.
  Convert with joint-batch.py or match-mix.py respectively, giving
  results/<ID>.csv and <ID>.raw in that order.
* 1922 runs rank1837.exe with 1911 and 1920. For 1923 take the 1838
  header and append mem1838.exe with Baseline, DLL, ID and workers.
  Order 1911 then 1920 at one then twenty workers.
* 1924 runs rank1924.exe with 1920. 1925 uses rank1888.exe with
  1911, 1920, 1911 and the hold1925.csv paths in order. Verify
  hashes before and after. Initial selection used joint-hold.ps1
  -TextMix. Use the saved manifest for replay.
* 1926 runs rank1835.exe with Baseline, 1911 and 1926. Run
  batch1927.exe with the same arguments and convert stdout with
  match-mix.py results/1927.csv 1927.raw.
* Run restore-check.ps1 to compare saved DLL and CSV hashes and
  validate profiles, counts, packet sizes and trial order without
  timing another benchmark.
