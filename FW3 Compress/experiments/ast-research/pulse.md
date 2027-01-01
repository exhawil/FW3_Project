# Faster ANS table construction and implicit peak counts

Local i7-12700H, Windows x64, clang-cl Alder Lake research DLLs.
RAM frames up to 4 MiB, original lengths supplied by the harness.
Follow [1543](run.md). No production edits, installation, competitor
retiming, desktop or Silesia runs.

## Decoding the existing command wire

[1549–1552](pulse-screen.cpp) write the 1517 two-lane shared stack
from the commands in each 1489 frame. Check against the exact command
section lengths in 1517 mode 5. Rotate 17 methods per section.
Mode 0 is always the original Windows::read with rank output. Other
mode numbers index the corresponding compile-time array in the
screen. Compare the 12-byte triples, including each rank, before
moving to the next candidate. Initial harness setup used a larger
diagnostic record with unused fields. Corrected the check to compare
only the three fields produced by the readers before collecting data.
Every sweep checks 48,295,034 commands per method over 11,875
sections and verifies all original frames. The hard set contributes
233,782 commands to screens even though its direct frames skip this
path. Single diagnostic passes on CPU 0, summed times in ms including
model construction. Compare within a sweep.

|Sweep|Mode|Change|Easy|Medium|
|---|---:|---|---:|---:|
|1549|0|Reference|102.287|188.121|
|1549|3|Raw shifts and BMI2 bit extraction|97.296|178.468|
|1549|7|Also plan adjacent widths together|98.071|181.820|
|1550|0|Reference|98.191|183.797|
|1550|4|Transition cache and delayed distance mask|98.277|179.172|
|1551|0|Reference|94.496|175.459|
|1551|1|Raw shifts again|94.246|176.169|
|1551|6|Rotate active lane each iteration|132.287|253.758|
|1551|11|PDEP for three transitions|101.260|189.022|
|1552|0|Reference|97.749|180.428|
|1552|10|Prefix masks, direct singletons and delayed mask|83.942|160.388|
|1552|16|Quarter lists, singletons and delayed mask|87.456|167.933|

[cmd-pulse.hpp](cmd-pulse.hpp) experiments with combining widths,
extracting the transition bits directly from the backwards input
word, reading two lane plans before either consumes bits, depositing
three state transitions with PDEP, and delaying the final distance
mask. The compiler emitted multiple stack loads and stores in the
two-lane loop. Forcing a lane swap made performance worse. Planning
both widths early did not produce a consistent speed win.

## Placement by symmetric difference

Every symbol gets one contiguous interval in normalized label order.
The wire maps each position through eight-bit reversal and assigns
ranks in ascending order of the resulting slots. [pulse-order.hpp](pulse-order.hpp)
stores the sets of slots for all 257 prefixes as four 64-bit words
each. XOR the two endpoints, enumerate the set bits from low to high
and emit both the rank and the destination. A singleton can use bit
reversal directly. The same 8,224-byte read-only chart serves the
encoder and decoder. A competing quarter-list representation used
45,760 position bytes plus offsets. It did not justify its size.

1553 uses mode 24704 from 1552 and encoder order 1. It preserves the
1543 packets. All 584 frames match standalone regeneration and restore
to the source. [1559](pulse-proof.cpp) enumerates all 32,896 nonempty
intervals by four methods. Check the full decoder table against the
reference with three-symbol distributions in all three alphabets
(98,688 tables) and compare decisions on one-bit-short payloads.
This covers every single interval, not every joint distribution.

[1560](pulse-build.cpp) isolates the encoder permutation over the
same models. Eight repetitions for each method per section and a
rotating order, comparing every 256-entry map to the original.
Times divided by eight in ms. The original reconstruction takes
12.938 / 15.455 on easy / medium and the mask with singleton takes
9.043 / 11.347. Quarter lists with a special case for aligned
power-of-two ranges reach 8.036 / 10.517. This accounts for a small
part of the complete encode. Do not project those percentages onto
whole frames.

## 1553 in the full path

[1554](results/1554.csv) uses one warmup, three single-worker and six
parallel trials, rotated against 1489 and 1543. Queue wall medians
in ms for 610,000,000 bytes. Check 9,636 restores, 584 cross-reads
and byte equality of all 1543 and 1553 packets.

|Set|Workers|1543 encode|1553 encode|1543 decode|1553 decode|
|---|---:|---:|---:|---:|---:|
|Easy|1|629.587|637.170|244.986|240.828|
|Easy|20|70.131|69.430|37.006|36.712|
|Medium|1|1592.650|1600.100|631.013|626.681|
|Medium|20|193.497|192.900|73.295|72.505|

1555 fresh-process medium peak working set was 604.402 vs 604.469
MiB with one worker and 886.480 vs 885.551 MiB with twenty. One
observation per cell. 1556 compares both decoders even on mutations.
1557 replays hold1524. 1558 selects a new 60-file panel by excluding
prior hashes. Check file hashes before and after measurement. One
warmup, six rotations, sums of frame medians. Decode on the replay is
82.202 vs 82.284 ms. On 71,507,732 new bytes in 63 frames, encode is
146.860 vs 145.057 ms, decode 53.294 vs 53.427 ms, packed size
18,402,069 bytes for both. No clear end-to-end improvement.

## Charging for probability metadata

[1561](pulse-meta.cpp) writes eight real variants of the normalized
frequency headers. Preserve every state and payload bit, decode the
new frequencies, check them against the original, then reproduce
the entire old section byte for byte. Count the stop bit, partial
byte and any peak index. Timers here include copying the payload
for the transcoder and are unsuitable for full encoder comparisons.

|Mode|Method|Easy B vs 0|Medium B vs 0|
|---|---|---:|---:|
|0|Existing Exp-Golomb|0|0|
|1|Omit the peak|−31,648|−39,347|
|2|Presence mask and positive values|+29,027|+15,858|
|3|Mask and omitted peak|−2,379|−23,236|
|4|Short form for all probability on symbol zero|−3,181|+2,987|
|5|Short form and omitted peak|−32,664|−35,675|
|6|Mask and folded differences|+52,357|+46,055|
|7|Differences and omitted peak|+359|−23,782|

With 256 states per model, one count is the exact residual after
the others are decoded. The most frequent symbol is usually already
known during normalization. 1562 reuses that index or recomputes it
when correcting an overshoot. It may choose a different index under
a tie than the standalone screen. Same bit cost. Store the peak
index in five or six bits according to alphabet size. Reject an
out-of-range index or a nonpositive residual. Use private frame
tags 226 and 227 exclusively in this experiment. They are incompatible
with 224 and 225. No release decoder change.

All 11,875 screen sections shrink with mode 1. In the direct path
only 11,467 such sections are active. Confirm the size prediction
for every frame, including the unchanged hard and random sets.
The 292 eligible frames all shrink. Complete framed output falls
from 1,486,663,783 to 1,486,592,788 bytes, a reduction of 70,995
bytes (0.0048%). Verify 584 exact reconstructions from 1489 with
the new independent packet generator and restore the source bytes.

[1563](results/1563.csv) repeats the rotated queue protocol with
1489, 1553 and 1562. Check 9,636 restores and require incompatible
direct versions to reject the other's packets in both directions.
Median wall time in ms.

|Set|Workers|Op|1489|1553|1562|
|---|---:|---|---:|---:|---:|
|Easy|1|Encode|563.899|630.617|631.443|
|Easy|1|Decode|223.109|235.883|235.192|
|Easy|20|Encode|61.808|68.936|69.448|
|Easy|20|Decode|36.219|36.907|36.555|
|Medium|1|Encode|1472.446|1638.563|1615.815|
|Medium|1|Decode|532.630|626.654|643.040|
|Medium|20|Encode|178.808|194.066|194.032|
|Medium|20|Decode|64.255|72.424|73.441|

1564 compares peak working sets in separate medium runs. 1553
and 1562 take 604.418 and 604.406 MiB with one worker, 885.891
and 886.070 MiB with twenty. The DLL grows from 2,875,904 to
2,877,952 bytes. 1565 repeats the protected section and frame tests,
comparing the new and reference readers of the new format on all
6,128 mutations. Both 1556 and 1565 pass 768 section restorations,
3,834 required errors, 171 guarded frames and 393 required frame
errors each.

|Panel|Files|Frames|Raw B|1553 B|1562 B|1553 / 1562 encode ms|1553 / 1562 decode ms|
|---|---:|---:|---:|---:|---:|---:|---:|
|1566 replay|52|61|108,897,941|28,630,161|28,623,378|221.311 / 222.391|82.758 / 82.433|
|1567 new|48|53|68,922,058|18,956,546|18,951,763|140.736 / 141.475|53.757 / 53.629|

Both panels shrink on every frame. Times are sums of frame medians.
The new panel contains DLL, EXE, LIB and TTF. Each new panel uses
its own manifest frozen after the corresponding DLL, with no SHA-256
overlap with earlier hold manifests. No file matches a size in the
four development sets. This checks whole files only. It does not
exclude shared fragments or establish representative performance.

## Integrity and decision

1568 repeats the full interval test on the residual-count wire.
Also reject 160 out-of-range indices or distributions leaving no
positive count for the omitted symbol. On one-bit-short input,
71,659 of 98,688 isolated model parses fail. The other 27,029
can describe a different model. The two readers agree on consumed
bits and entries in each accepted case. An isolated frequency stream
cannot establish integrity. [1569](pulse-integrity.cpp) changes
the top model of one large command-bearing block per eligible frame.
Move the stop bit down one position, flip the first model bit, or
set the five-bit peak index to 31. Adjust the block size if the
shortening crosses a byte. All 876 altered frames are rejected.
Verify all 584 unmodified frames too. This is bounded evidence.

Keep 1543 as the control. Retain the order chart as an independently
verified technique. Neither 1553 nor the incompatible 1562 justifies
promotion. The gain from removing one count is consistent but small,
and the 1562 medium reader is still about 21% slower than 1489 at
one worker. Avoid more sweeps of lane counts and shift sequences.
Next investigate the larger bypass payload. In particular measure
how much of the distance residual can be predicted from nearby
match positions after charging for all predictor choices.

## Reproduction

Use the layout in [run.md](run.md) and the archived br<ID>.cmd and
lab<ID>.cmd commands under AST Bench/research1075/<ID>. Use the
matching snapshots for earlier screens. Preserve the local dependency
versions. SHA-256 for 1553 is
`F8E3523AB0159EF6B148268B91C8359FFAF913189C64BFD7D1F7C83C879C3AC2`
and for 1562 is
`FF5F4934DD12552D704EA2AF613C2AE29B4BAEA0E12717756A9BFDC38C4A2DF0`.

* 1549–1552, 1560 and 1561 run rank<ID> with Baseline and duo1489.dll.
  1553 and 1562 append their corresponding direct DLL. 1559 and
  1568 take no arguments. 1569 takes Baseline and duo1562.dll.
  Save stdout to results/<ID>.csv and run
  `py -B pulse-check.py results/<ID>.csv`.
* For batch, memory, guarded frames and real panels, use the 1544–1548
  procedure. IDs 1554–1558 use versions 1543 and 1553. IDs 1563–1567
  use 1553 and 1562. First control 1489 for batch and memory, 659
  for panels. Replay hold1524.csv, then use hold1558.csv and
  hold1567.csv respectively. Use run-hold.ps1 only for fresh panels.
  Check file hashes before and after each run. Verify with
  `py -B weave-check.py results/<ID>.csv`, appending the raw path
  for 1554 and 1563.
