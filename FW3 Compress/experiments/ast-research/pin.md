# Pinning, a single binary and stream-relative probing

1853 onward. Local i7-12700H, Windows x64, four development classes,
610,000,000 bytes each. Use RAM frames of at most 4 MiB as in
[1832–1852](miss.md). The caller supplies lengths. Count every emitted
byte. No archive index, file I/O, production, desktop or Silesia changes.

## Does selecting a loop by core pay off?

[1853](results/1853.csv) repeats the exact 1851 executable with three
copies of 1818. The three module handles must differ. Codec IDs 1835
and 1836 in this control label the two copies, both SHA-256 identical
to 1818. Pin workers to the same logical processors as 1851, load
the input first, warm up and run all six orders followed by the same
orders in reverse. Check matching worker and processor before and
after each frame. No timed trials removed.

[1854](results/1854.csv) and [1855](results/1855.csv) exercise the
two paths of one new binary against 1818. The scheduler provides the
core class. The loop selector in [route-slot.hpp](route-slot.hpp)
is thread-local and defaults to the general loop. Dispatch once per
eligible block in [slot.hpp](slot.hpp) outside the search. Each path
preserves all 584 packets, 1,485,834,915 bytes. Verify both directions
and reject 1,156 malformed inputs per path. DLL size rises from
3,148,288 to 3,344,384 bytes. This includes research code. The first
build attempt had no scratch subdirectory and yielded no measurements.

[1856](results/1856.csv) compares 1818, the general loop (139) on
all cores, and 139 on P plus 187 on E. The latter two share one
adapter and context per worker. Set the lane outside the clock.
Restore through 1818 for all arms and cross-decode the reference
with the new DLL outside timing. Check exact packets across modes
and every restored byte. There are 11,388 batch round trips each in
1853 and 1856. In the 1856 easy control warmup worker 16 acquired no
frames. It reached the barrier. The first validator expected twenty
finish timestamps even for warmup. Use only scored rounds for finish
statistics while still validating every warmup row. Every scored
round had all twenty workers.

Each cell gives median paired percent change against arm 0 and
wins out of twelve. Negative means faster or fewer cycles.
Cycles are the sum over workers and frames.

|Run|Class|Arm 1 time|Arm 2 time|Arm 1 cycles|Arm 2 cycles|
|---|---|---:|---:|---:|---:|
|1853 null|Easy|+0.531 (5)|−0.280 (8)|+0.210 (5)|+0.250 (3)|
|1853 null|Medium|+2.512 (4)|−1.423 (9)|+0.448 (3)|−0.745 (7)|
|1856 dual|Easy|−1.288 (8)|−0.417 (7)|−0.035 (6)|−0.612 (9)|
|1856 dual|Medium|−0.894 (7)|+0.496 (4)|+1.021 (5)|+0.586 (4)|

Even identical modules can differ by 1.305% in medium cycles across
all twelve paired trials comparing arm 2 to arm 1. These observations
are not a confidence interval. In the single binary, selecting by
core costs 1.030% in medium time against the general loop, with three
wins. Keep 1818. There is no demonstrated parallel improvement.

[pin-compare.py](pin-compare.py) restricts comparisons to frames
receiving at least two timed observations on the given class in each
arm. Sum the median cycles of each eligible frame. In 1851 the second
alternative uses the *same* 1818 on P as the control, yet shows
−1.796% on 134 medium P frames. In 1856 the hybrid vs fixed general
differences are −0.461% for 137 medium P frames on identical code and
−0.466% for 91 medium E frames on different loops. This subset excludes
many frames. It cannot establish an E-core benefit under full load.

## Choosing the first continuation by the current key

[1857](results/1857.csv) changes only the first advance after a failed
initial attempt on the normalized route. A pair checks six bytes at
P and P+1 plus a four-byte recent-distance match at P+2. Advancing
by two positions brings the full key at P+2 into the next pair.
Its last byte is P[7], already inside the word. The position tests
use the frame offset, preserving output when the source buffer moves.
Earlier [1259](probe-policy.md) shifted individual keys within each
pair. This test keeps both keys and their backfills intact.

Compare with 1835 on all 146 medium frames. The 52 regular frames
stay identical across all modes. Require byte-identical mode 0 and
repeatable packets for each mode across three rotated passes.
Verify all 3,504 restores, plus the first 1,168 packets through
1835. Measure on CPU 0. Sum per-frame medians over the 94 affected
frames. The size deltas apply to the full 230,048,698-byte control.

|Mode, take two when true, else three|Δ bytes|Smaller / larger|Δ commands|Encode ms|M cycles|Decode ms|
|---|---:|---:|---:|---:|---:|---:|
|0 never|0|0 / 0|0|906.521|2415.493|346.773|
|1 even position|−396,976|86 / 8|190,544|910.747|2434.511|347.872|
|2 odd position|−249,254|81 / 13|156,558|912.694|2438.199|346.538|
|3 position mod 4 equals 2|−109,406|74 / 20|73,160|913.404|2433.827|347.100|
|4 position mod 4 nonzero|−468,520|87 / 7|231,355|914.492|2433.628|347.115|
|5 P[7] zero|−257,260|82 / 12|60,636|908.042|2425.634|346.702|
|6 P[7] at most 3|−248,360|82 / 12|57,954|908.498|2429.995|347.183|
|7 P[7] equals P[6]|−260,324|84 / 10|108,523|911.858|2437.217|347.413|

[1858](results/1858.csv) replays the best size and lowest extra
cycle cost choices on the same 265 files used in 1852. The files
were outside this selection screen and have been used in previous
development tests. All input file hashes matched before and after.
Use one warmup, all six orders and 6,069 verified restores through
1835. Also decode the warmup with 1857. Check both the control
packet and repeatability of every mode byte for byte.

|Mode|Bytes|Smaller / larger|All 289 encode ms|Changed 111 encode ms|All M cycles|
|---|---:|---:|---:|---:|---:|
|0|119,471,605|0 / 0|766.812|299.850|2054.628|
|4|119,310,182|107 / 4|769.383|302.015|2061.177|
|5|119,369,028|101 / 10|768.188|301.623|2058.260|

Both save bytes. The observed total encode times increase 0.34%
and 0.18%. Neither establishes a speed gain. Even where a closer
probe fails, every subsequent probe in the run can land one byte
earlier, changing both search and insertion history.

## Returning to the original stride

[1859](results/1859.csv) tests whether a short initial step can
avoid an extra probe later. Same driver and controls as 1857. The
first anchor-relative offsets before further stride growth are shown.
For conditional rules retain the original 3,6,9 sequence when the
condition is false. Measure the same 94 frames.

|Mode|Step condition and offsets|Δ bytes|Δ commands|Encode ms|M cycles|Decode ms|
|---|---|---:|---:|---:|---:|---:|
|0|3,6,9|0|0|893.725|2390.373|342.668|
|1|2,6,9|−5,108|65,753|910.054|2429.902|344.159|
|2|2,5,9|−435,288|164,633|910.808|2433.412|345.449|
|3|2,7,10|1,046,474|−363,927|910.801|2430.879|343.304|
|4|P[7] zero, 2,6,9|−47,301|34,036|912.706|2438.422|343.331|
|5|P[7] zero, 2,5,9|−172,269|47,565|913.134|2441.505|343.770|
|6|Position mod 4 nonzero, 2,6,9|126,274|1,168|910.246|2431.793|344.298|
|7|Position mod 4 nonzero, 2,5,9|−142,501|89,779|912.750|2439.708|343.298|

Every correction added 2.81–3.48% to the measured Slot time and
1.83–2.17% to total encode time. Even mode 3, which issues far
fewer commands, loses time. All seven add a distance test to the
continuation loop. This test does not isolate the instruction cost
from changed search histories. Reject these variants.

[pin-trade.py](pin-trade.py) compares net changes in the number of
commands and bytes entering the Wide writer. In 1849 constant advance
two cuts Wide input by 2,028,982 bytes for 339,669 extra commands and
851,451 bytes of net savings. Keeping only P[7] zero in 1857 cuts
Wide input by 488,695 bytes for 60,636 extra commands and 257,260
bytes saved. This gives 4.24 vs 2.51 net bytes saved per additional
command. The ratios reflect whole parses. They are not prices for
individual matches or estimates of the encoded literal size.

## Fixed build

[1860](results/1860.csv) compiles 1857 mode 5 without the screen
or timing counters. Its DLL is 3,149,312 bytes, equal to 1835 and
1,024 bytes above 1818. Compare to 1857 set to 5, including all
584 frames, both decoders and 1,156 malformed cases. The resulting
1,485,577,655 bytes exactly match the instrumented writer, with
229,791,438 bytes on medium. Every non-medium frame has the original
packed length.

[1861](results/1861.csv) compares 1818, 1860 and 1835 on CPU 0.
Use one warmup and all six orders per frame, rotate buffer positions
and verify all 6,132 timed and warmup round trips. The original and
changed encodings are cross-checked through the other readers before
timing. Sum per-frame medians. Time differences between 1818 and
1835 on the normalized route include binary layout and noise.

|Subset|1818 encode / decode ms|1835 encode / decode ms|1860 encode / decode ms|1860 vs 1835 encode cycles|
|---|---:|---:|---:|---:|
|Easy|549.444 / 197.742|535.868 / 197.606|537.058 / 197.204|+0.096%|
|Medium|1410.481 / 510.375|1405.765 / 513.317|1406.764 / 510.220|+0.099%|
|94 changed|905.473 / 345.984|902.721 / 347.603|902.483 / 345.732|−0.049%|
|52 regular|505.008 / 164.390|503.044 / 165.714|504.281 / 164.488|+0.365%|

The first validator used the batch order for the last two permutations.
Correct it to follow ticket-pair.cpp and check all existing rows again.
No data were discarded. Relative to 1835 the fixed policy saves
257,260 bytes (0.112% of medium) for +0.071% encoder time. On the
changed subset exactly 47/94 frames are faster. Decode time drops
0.603% for medium, including gains on unchanged inputs. Avoid
attributing this to the policy. Compared with 1818, the 2.25% easy
encode time reduction is consistent with the previous text change.

[1862](results/1862.csv) reuses the six panels from 1858. Verify
hashes before and after. The 1860 writer matches the 1857 mode 5
packet on every frame. On CPU 0, alternate the first writer across
six passes after a warmup. Check 4,046 packet and restore pairs and
cross-read both packets before timing. Sum per-frame medians.

|Frames|Build|Bytes|Encode ms|Decode ms|Encode M cycles|Decode M cycles|
|---|---|---:|---:|---:|---:|---:|
|289|1835|119,471,605|758.169|274.405|2030.480|736.119|
|289|1860|119,369,028|759.709|273.377|2032.467|733.000|
|111 changed|1835|49,890,805|297.892|114.189|798.157|306.380|
|111 changed|1860|49,788,228|299.212|113.776|801.499|305.243|

Retain 1860 as a size candidate and 1818 and 1835 as controls.
Saving 102,577 bytes for 0.20% more encode time on this panel
does not prove a speed win. Next examine the entropy cost of the
additional commands and test on a fresh validation set. The fixed
binary still needs a parallel comparison.

## Reproduction

Use the numbered snapshots under AST Bench/research1075 and the
pinned build dependencies from [Route](route.md). Keep a separate
scratch directory for each new DLL with the same codecs.h as 1835.
Use br1854.cmd, br1857.cmd, br1859.cmd and br1860.cmd in the toolchain environment
then copy duo.dll to duo<ID>.dll in the common scratch folder.
Use lab<ID>.cmd for each new driver. Baseline is the fixed panel root.

* 1853 uses batch1851.exe with Baseline, duo1818.dll and two distinct
  copies under the names pin1853-1.dll and pin1853-2.dll. 1856 uses
  batch1856.exe with Baseline, duo1818.dll and duo1854.dll. Save
  stdout to <ID>.raw and run miss-hybrid.py results/<ID>.csv <ID>.raw.
  Its three paired columns compare 1/0, 2/0 and 2/1.
* 1854 and 1855 use rank<ID>.exe with Baseline, duo1818.dll and
  duo1854.dll. The lane is a driver compile-time parameter.
* 1857 and 1859 run rank1849.exe with Baseline, duo1835.dll and the
  corresponding DLL. The original mode 0 must still match 1835.
* 1858 runs rank1858.exe with duo1835.dll, duo1857.dll and the files
  in hold1841, hold1524, hold1700, hold1607, hold1717 and hold1740
  manifest order. Check the listed SHA-256 digests before and after.
* Run rank1860.exe with Baseline, duo1857.dll and duo1860.dll.
  Run rank1861.exe with Baseline, duo1818.dll, duo1860.dll and
  duo1835.dll in that order.
* Run rank1862.exe with duo1835.dll, duo1860.dll, duo1857.dll
  and the 1858 file list with the same input hash checks.
* Write rank driver stdout to results/<ID>.csv. Run pin-check.ps1
  to verify archived files, validate rows and recompute the results.
