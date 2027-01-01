# Interleaved command states and a direct encoder

1515–1525. Follow [the conditional command transcoder](cmd.md).
Local i7-12700H. Four resident sets of 610,000,000 bytes with 1,000
files per set. 4 MiB frames and their original lengths are supplied
by the harness. Numbers include in-frame metadata, models, the
digest and command state. No archive filesystem work, desktop or
Silesia access, production changes or competitor retiming.

## 1515–1517. Where the dependency remains

[cmd-weave.hpp](cmd-weave.hpp) stripes three tANS states per lane
across command ordinals. Each lane advances its literal symbol early
as in 1511. All lanes share seven probability models. Resolve ranks
in original order so the three recent distances are common to all
lanes. At log 8 each initial state fits one byte. In the two-lane
case the count and six states occupy the same eight bytes as 1511.
Optional separate bypass bits cost a three-byte size and a stop bit.
An independent stack per lane instead needs three bytes per boundary
and a stop bit per stack. A lane with no commands is valid.

Each screen verifies the underlying 584 frames and then checks every
length and distance after each alternative encoding of 48,295,034
commands. Section timers include model construction, output and
expansion to 12-byte triples. Rotate methods once per section.
Single screens are diagnostic only. Exclude the checks and the rest
of the frame from these microsecond counters.

* 1515 modes 0/1 use one lane, 2/3 use two, 4 and 5 use three and
  four. 1,3,4,5 select history updates using ranks. 6–9 repeat
  those lane counts with separate bypass data. Modes 0 and 2 take
  311.83 and 317.70 ms to decode medium. The extra states alone do
  not resolve the serialized input pointer. Mode 0 checks the same
  command stack bytes and initial state values as the 1511 encoder.
* [cmd-window.hpp](cmd-window.hpp) loads a 64-bit record with
  transition width, bypass width, destination base, gap class and
  decoded value base. Add width fields without carries across byte
  boundaries. The two extra bits in the experiment configuration
  select a combined window extraction and a separate rank pass.
  1516 compares this against the original lookup. Clang had outlined
  the per-command lambda. In the object file for two separate stacks
  and delayed ranks the reader called the step function repeatedly.
  1517 explicitly inlines the step. The same reader now contains
  the bit extraction instructions without calls to that lambda.
  Check packed lengths against 1516 for all modes and frames.

|Mode|Lanes, arrangement|1516 medium read ms|1517 medium read ms|Medium B vs 1489|
|---|---|---:|---:|---:|
|0|1 original lookup|318.79|282.44|−724,405|
|1|1 packed|298.20|261.42|−724,405|
|2|1 combined extraction|293.78|261.59|−724,405|
|3|1 delayed rank|290.74|244.76|−724,405|
|4|2 shared|295.07|253.63|−724,632|
|5|2 shared, delayed rank|285.11|245.83|−724,632|
|6|2 separate|293.65|251.27|−702,295|
|7|2 separate, combined|297.52|249.62|−702,295|
|8|2 separate, delayed rank|282.63|260.26|−702,295|
|9|3 separate|293.98|256.40|−661,350|
|10|4 separate|293.07|250.69|−620,668|
|11|4 separate, delayed rank|286.45|241.29|−620,668|

Keep the two-lane shared wire for the first direct integration.
It saves the most bytes here without additional stack boundaries.
The x86 BMI2 instructions are specific to these local research builds.

## 1518–1522. Direct command output and complete restoration

[cmd-native.cpp](cmd-native.cpp) reads the pinned parser's match
store, including the long-length exception. Resolve its offset
codes using the original repeat registers captured at block start.
Build our own history in the same forward pass and fetch lengths in
reverse during emission. A conservative bound permits direct writes
to the caller buffer. When insufficient for this bound, encode into
thread scratch and copy only a fitting result. Raw and constant blocks
retain the original fallback decisions except as discussed below.

[duo-build.ps1](duo-build.ps1) inserts the private C++ calls into
scratch copies of the pinned block compressors and decompressors.
The original files are untouched. Tag 224 includes a 128-byte pair
dictionary. Tag 225 omits it when there are no wide literal sections.
Input still follows 1489 eligibility. Nonselected frames keep 139
or 175. Match search, standard literals, block management and parts
of the outer frame still use upstream code. The command ANS and
history are local implementations. Only the isolated research DLLs
understand this tag combination. No user setting is added.

[cmd-direct.cpp](cmd-direct.cpp) restores both frames, then separately
parses the 1489 output and regenerates the expected packet. Change
the digest and truncate each direct output and require rejection.
1518 agrees on 581/584 whole packets. 1520 parses the three other
pairs and compares all blocks. Twelve constant blocks moved from
one byte to 56. The original RLE detection threshold was 25 bytes,
below the new minimum for these sections. The dictionary trailers
and all other blocks agree. In 1521 lift the private probe threshold
to 128 and retain both the actual constant test and the first-block
exception. All 584 direct packets now match standalone regeneration.
1518 resolves ranks in the decode loop. 1521 uses a separate pass
and allows overlapping speculative 16-byte copies via memmove when
the true match fits within the distance. The two speed changes are
bundled. No attribution to either change alone.

|Set|1489 B|1518 B|1521 B|1521 change vs 1489|
|---|---:|---:|---:|---:|
|Easy|51,287,850|51,154,192|51,153,642|−134,208|
|Medium|231,380,889|230,656,367|230,656,257|−724,632|
|Hard|594,851,986|594,851,986|594,851,986|0|
|Random|610,001,898|610,001,898|610,001,898|0|
|Total|1,487,522,623|1,486,664,443|1,486,663,783|−858,840|

1519 measures 659, 1489, 1518 on four sets. 19,272 queue restores.
1518 loses every single and parallel pair vs 1489 on medium. 1522
compares 1489, 1518 and 1521 on both affected sets. 9,636 queue
restores and 584 cross-reads between the direct builds. One warmup,
three single passes pinned to CPU 0 and six 20-worker passes, rotating
order. Verify each output after timing. Medians in ms, encode / decode.
Percentage changes use median paired ratios within a run.

|1522|1489|1518|1521|1521 vs 1489|
|---|---:|---:|---:|---:|
|Easy 1|567.701 / 220.450|651.029 / 286.463|652.270 / 286.436|+15.94% / +29.93%|
|Easy 20|62.445 / 35.480|68.685 / 36.236|69.391 / 36.701|+10.95% / +3.68%|
|Medium 1|1437.436 / 519.288|1604.947 / 694.648|1604.463 / 671.301|+10.86% / +29.27%|
|Medium 20|175.397 / 64.277|195.014 / 75.780|193.597 / 76.311|+10.59% / +18.36%|

All 1521 pairs lose to 1489. The 3.89% paired improvement in medium
single decode vs 1518 wins three of three, but parallel decode loses
four of six. No claim of a speed win for the integrated path.

## 1523–1525. Memory, independent data and guards

1523 uses a fresh process per configuration, touching inputs and
worker buffers before DLL load. One encode and checked restore of
all 146 medium frames per case. Peak working set / growth above
the prior peak in MiB. A single observation per cell.

|Workers|1489|1518|1521|
|---|---:|---:|---:|
|1|603.188 / 7.387|605.664 / 9.875|605.660 / 9.879|
|20|877.051 / 119.766|893.719 / 136.434|893.797 / 136.516|

1524 freezes the DLL before choosing 52 files by hash exclusion
from prior hold manifests. Check their hashes before and after.
108,897,941 bytes, 61 frames, one warmup and six rotations, 1,281
restores. Summed frame medians for 659 / 1489 / 1521 are 185.111 /
197.499 / 224.518 ms encode, 63.898 / 67.392 / 91.048 ms decode.
Output totals 28,945,867 / 28,771,999 / 28,630,161. Changes vs 1489
are −14,825 DLL, −17,034 EXE, +762 headers, −88,047 libraries and
−22,694 TTF. The 57 non-header frames shrink and all four header
frames grow. This is a local binary-heavy sample.

[cmd-edge.cpp](cmd-edge.cpp) checks both ends of a protected region.
768 section restores with synthetic extremes, 3,834 required errors,
6,128 arbitrary mutation probes where rejection is not mandatory.
171 complete guarded frames over nine families and 19 sizes, 131 on
the private path with 393 required rejections. This does not qualify
the prototype for untrusted input.

## Decision and reproduction

Keep 1489, 659 and production unchanged. The extra 0.058% reduction
in aggregate size costs too much time and scratch. Avoid another
lane-count sweep. Next isolate direct encoder cost between rank
conversion, model construction and reverse emission. The largest
private allocations also have disjoint lifetimes during command
encoding and literal compaction. Test sharing them with an exact
wire comparison. The direct code makes both experiments possible.

Use the same pinned dependencies and scratch layout as [cmd](cmd.md).
Each numbered snapshot in AST Bench/research1075 holds sources,
the compiler command and binaries. Use matching sources, especially
1518 before the probe fix. Build br1518.cmd and br1521.cmd with
codecs.h in their private duo<ID> scratch paths and copy duo.dll
to duo<ID>.dll. Use lab<ID>.cmd for drivers and collect stdout as
results/<ID>.csv, except the two queue tests below.

* 1515–1517 run rank<ID> with Baseline and duo1489.dll. 1518, 1520,
  1521 add the corresponding direct DLL, using 1518 for 1520.
* 1519 runs batch1519 with Baseline, next659.dll, duo1489.dll,
  duo1518.dll, 4, 4, 1518. 1522 runs batch1522 with Baseline,
  duo1489.dll, duo1518.dll and duo1521.dll. Save <ID>.raw.
* 1523 runs mem1523 with Baseline, DLL, ID and worker count, first
  one then twenty workers and IDs 1489, 1518, 1521 in order. Use
  the same header as 1491. 1524 runs hold1524 with next659.dll,
  duo1489.dll, duo1521.dll and paths from hold1524.csv in order.
  Selection used wide-hold.ps1. 1525 runs rank1525 with duo1521.dll.
* Use the current `py -B weave-check.py results/<ID>.csv` with the
  earlier results present. Append the raw path for 1519 and 1522.
  This normalizes the repeated group headers and verifies every row.
