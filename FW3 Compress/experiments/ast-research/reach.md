# Growing match history inside a frame

Local i7-12700H, 4 MiB frames in memory, 659 reference, unchanged
wire format, checksum and decoder. Research only. No desktop or
Silesia run. The test harness requires trusted inputs. Build like
1273 with fixed 799 for 1279 or -WalkFixed 0 for the selectable
timing DLLs. Keep the original reference DLL. Commands, snapshots,
drivers and results are in AST Bench/research1075/ID. Unless noted
run the driver with Baseline next659.dll encodeID.dll then extra
arguments below, save stdout as results/ID.csv and validate with
py -B reach-check.py results/ID.csv from this directory.

## 1279 | Predict the next region with already emitted commands

[Raw output](results/1279.csv) from [reach-audit](reach-audit.cpp).
Measure only the 94 normalized frames of medium. Verify identity to
659 on encode and byte restoration. The first diagnostic aborted
because it allowed only 32 records. The entropy splitter created
25–52 internal blocks per frame, 3,987 in total. Use 64 records and
reject overflow. In 1273 the 2,990 rows per model were fixed 128 KiB
regions, independent of the internal boundaries. All 14,372,370
ordinary matches agree by frame between 1273 and 1279.

At each region end, take the last complete entropy block at or before
the boundary. Normalize counts to 128 KiB. Compare to the next region's
sum of clipped candidate lengths recovered by the 18-bit shadow in
1273. There are 2,896 within-frame transitions. The shadow is costly
and its overlapping lengths do not represent actual size savings.

| Prior signal | Pearson correlation | Share of upcoming offer lengths in top fifth |
|---|---:|---:|
|Probe pairs in previous region|0.082|22.26%|
|Total commands|0.033|19.88%|
|Literal bytes|0.056|20.37%|
|Explicit offsets over 512 KiB, every 32nd command|0.189|25.85%|
|Explicit offsets over 512 KiB, all commands|0.205|27.23%|
|Clipped offers, previous region|0.481|38.98%|

The expensive counts include a strong position effect. Holding the
decision point fixed at 2 MiB, sampled long-offset density over the
last four completed blocks had correlation −0.05 with the remaining
offer lengths on full frames. Avoid an extra command scan. Instead,
measure whether the frame position alone earns enough by reducing
the early working set. Of 6,211,032 overlapping offer bytes across
all regions, 8.5% fall in the first MiB and 30.4% in the first two.

## 1280–1281 | Keep the history when the table expands

[Implementation](reach-lab.hpp) uses 16 to 18 high hash bits and
four-byte slots. Keep the fingerprint identical to 659 at every
level. Duplicate the parent into both children from the end of the
vector toward the front. The original 16 high bits always agree.
Combining those with the low source word uniquely identifies the
six-byte key under the odd multiplier. An entry in the wrong child
cannot cause a false match. The vector may retain capacity for the
largest level previously used. Only the active prefix is cleared.
No decision uses a later block or the identity of a file.

[1280](results/1280.csv) uses gap-screen 800 12. One warmup, five
rotations on CPU 0 and 19 normalized medium frames. Sum frame medians
in ms, 1,596 verified round trips. Changes apply at the next internal
block start after the threshold. 800–803 go from 256 to 512 KiB at
0.25, 0.5, 1 and 2 MiB. 804–807 go from 512 KiB to 1 MiB after 1,
1.5, 2 or 2.5 MiB. 808–811 combine the two steps at 0.5 or 1 MiB
and 2 or 2.5 MiB.

| Mode | Bytes vs 659 | Encode | Decode |
|---|---:|---:|---:|
|659|0|172.045|66.022|
|654 in build|0|173.102|66.879|
|800|+32,085|169.153|66.498|
|803|+711,578|167.611|66.723|
|807|−132,062|174.220|65.858|
|808|−110,494|175.751|65.899|

[1281](results/1281.csv) compiles reach-unit.cpp with MSVC /O2 twice,
default and /arch:AVX2. Pass no arguments. Each build checked 80
expansions, 19,922,944 words including untouched suffixes and 3,474
threshold decisions with varied block lengths. Include fresh and
reused allocations. This tests the expansion independently of the
encoder and does not measure its speed.

## 1282–1283 | Pay for the larger table only near the end

[1282](results/1282.csv) uses gap-screen 812 12. Another 1,596
verified round trips. Every mode starts at 256 KiB. Increase to
512 KiB at (1 + floor((id − 812) / 4)) × 128 KiB, then to 1 MiB
at (22 + 2 × ((id − 812) mod 4)) × 128 KiB. The first step of
814 starts at 128 KiB and its second at 3.25 MiB. For 816 these
are 256 KiB and 2.75 MiB. They reduced size by 37,711 and 67,185 B.
Summed median encode times fell 1.85% and 0.66% vs 659, smaller
than the 2.14% difference between controls. Check both on full data.

[1283](results/1283.csv) runs reach-full with encode1282.dll 814 816.
Same FIFO queue as 1277, one warmup and five rotations at one worker,
ten at 20 workers. The second half of the parallel run reverses the
rotation. 12,410 checked round trips plus cross-reading the five final
outputs with 659. Control streams matched byte for byte. All candidates
matched the original on the 52 unchanged frames. Compare overlapping
frame sizes with the earlier screens. The whole harness peaked at
3,177.45 MiB including large reference arrays and input buffers.

| Mode | Bytes | Encode ms 1 / 20 | Decode ms 1 / 20 |
|---|---:|---:|---:|
|659|236,699,122|1426.424 / 178.799|532.297 / 64.392|
|654 in build|236,699,122|1441.348 / 178.365|532.502 / 64.601|
|800|236,874,514|1442.260 / 179.475|532.181 / 64.824|
|814|236,498,607|1446.974 / 183.016|520.709 / 64.647|
|816|236,240,136|1437.723 / 187.339|526.133 / 64.462|

800 grew on 90 of 94 normalized frames. 814 and 816 shrank on 89
and 85. 816 saved 458,986 bytes but lost all ten parallel encode
pairs. For 816, the sums of per-frame median encode cycles increased
on the normalized route by 2.90% single and 6.34% parallel. Even
unchanged frames varied by −0.76% and +2.37%. The counters include
table migration, changing commands and all other encoder work. They
cannot identify a specific CPU cache stall. None qualifies for a
new default. Do not infer a repeatable decode gain from 3/5 or 2/5
wins using an unchanged decoder.

## 1284–1287 | Integrity and disposition

Use decode-edge with Baseline next573.dll next659.dll encode1282.dll
and modes [800](results/1284.csv), [814](results/1285.csv) and
[816](results/1286.csv) respectively. Each checks 644 guarded streams
across 46 sizes and seven patterns. Verify deterministic output,
cross-read with both archived readers, reject a bad checksum,
short buffer and truncated input. Each changed 35 lengths on the
normalized pattern. [1287](results/1287.csv) repeats 1281 with all
24 modes. Both scalar and AVX2 checked 49,807,360 words, 200
expansions and 6,983 decisions each.

Keep 659 and the existing sparse candidate 757. Do not spend a
fresh validation batch or remeasure Silesia on these results.
Stop varying history capacity. A separate direction is to measure
regularities between successive explicit offsets after matching.
1190 only reassigned legal repeat codes. Check the cost of predicting
the remaining distance magnitudes with block-local deltas, counting
all side information and exact restoration before timing a new format.
