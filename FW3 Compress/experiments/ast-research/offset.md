# Recent-distance neighborhoods in the offset stream

Isolated research format, local i7-12700H, 659 control. Use only on
the lab's own frames. Never emit these streams from the application
or feed them to a standard Zstd decoder. No release, remote system,
competitor, Silesia or holdout changes. All quoted sizes include the
outer digest, frame wrapper, transformed data and one new map byte
per experimental frame, even on a pass-through. The harness supplies
frame lengths as in the other 4 MiB experiments.

## Rationale

[1102](short-references.md) used extra offset symbols and a zigzag
residual relative to the preceding explicit distance. 1190 changed
legal repeat-code choices without altering the format. This study
changes the rank of an explicit distance based on the three resolved
repeat registers just before the match. Those registers may have
been updated by repeat commands. Never change a match boundary or
a repeat code. The writer advances history using the real distances.
The reader must undo the transform before history advances, including
in the last-sequence, refill and split literal paths.

## Implementation and checks

[Map](offset-map.h) and [build script](offset-lab.ps1) generate private
objects in scratch. Build eg1288.cmd with the 659 settings (573, WalkLab,
WalkFixed 654, Segments, DecodeLoop 15) to prepare dispatch.obj, paired.obj
and decode15.c. Then use offID.cmd and labID.cmd from the matching local
AST Bench/research1075/ID archives. Use the matching snapshot of the
script for each run. Each driver gets Baseline then next659.dll and
the arguments below. Redirect stdout to results/ID.csv, run
py -B offset-check.py results/ID.csv. Do not mix arbitrary Zstd headers
or objects. The reference DLL digest is
E5AE0883F3A50FF55BB5EE9A6CAACEC86A4039715D7017CF0E93C928CE6C02BA.

* offset-screen uses a hook directly before entropy coding. Check every
  possible distance 1 through 4,194,304 with a changing deterministic
  history and extra cases around small centers and the window edge.
  For permutations test both directions, for reserved ranges test the
  canonical encoder output. This is not exhaustive over histories.
  Then use every 11th frame starting at zero in easy and medium. Check
  every restored byte, reset the selector before decode and demand byte
  identity to the original control with the transform disabled.
* Fixed mode builds use -Fixed ID -Fused to integrate the transform
  into the match writer. Keep the pre-entropy hook for blocks that
  bypass the parser, including short inputs. Cross-check fixed outputs
  byte for byte with the separate pass. The fixed reader accepts only
  its map. A fixed map in this study is a build choice, never a user
  setting.
* offset-edge runs 53 boundary lengths from 47 to 4,194,304 bytes,
  seven patterns, guarded input, compressed and restored buffers.
  Verify both implementations and require rejection of an unsupported
  map, altered checksum, short destination and truncated payload.
* offset-full uses the in-memory queue on four sets of 610,000,000
  bytes. Rotate three implementations. After one warmup per mode,
  use three CPU 0 runs and six 20-worker runs for easy and medium.
  Reverse the rotation for the second three parallel trials.
  Hard and random have a verification pass only. All sizes must
  match across trials, including overlaps with the smaller screens.
  Compare final streams with the independent writer pass and read
  each of them with the generic inverse outside timing. Process
  peaks include the input and all reference arrays.

## 1288–1289 | Move a neighborhood to cheaper codes

[1288](results/1288.csv) tests IDs 1–48. In modes 1–36 move a range
around the predictor to the front of a suffix of positive distances,
shifting intervening distances upward. Vary the suffix, width and
predictor. Modes 37–48 only move the two neighbors, leaving the center.
[1289](results/1289.csv) tests 49–78 with successive permutations in
transformed coordinates. Invert in reverse order. Each step remains
bijective even for overlapping neighborhoods. Some parameter pairs
are equivalent, for example 69 and 76. Count settings, not distinct
outputs. Driver arguments are encode1288.dll 1 48 and encode1289.dll
49 78. Across both screens 2,240 verified experimental and control
round trips. Controls sum to 4,652,658 and 22,446,990 bytes on the
14 easy and 14 medium samples.

| ID | Predictor order | Easy delta B | Medium delta B |
|---|---|---:|---:|
|3|Most recent|−3,074|−9,773|
|9|Second most recent|−27,194|−10,341|
|15|Third most recent|−13,707|−5,903|
|74|Third, second, first|−32,271|−15,195|

9 uses width 16 at base 125. 74 uses width 16 at base 61. Both
improved all 28 sampled frames. No timing inference from these screens.

## 1290–1291 | Integrated writer

[1290](results/1290.csv) and [1291](results/1291.csv) use offset-edge
and offset-full with encode1290.dll encode1291.dll encode1289.dll.
742 guarded streams, then 10,512 full-set frame round trips. Peak
3,599.8 MiB for the complete harness. Times are medians in ms.

| ID | Total bytes | Easy encode 1 / 20 | Easy decode 1 / 20 | Medium encode 1 / 20 | Medium decode 1 / 20 |
|---|---:|---:|---:|---:|---:|
|659|1,493,113,887|574.172 / 59.390|219.871 / 35.996|1353.647 / 166.898|501.951 / 61.011|
|9|1,492,757,500|605.173 / 62.946|277.404 / 36.971|1416.182 / 173.406|631.500 / 68.227|
|74|1,492,648,095|670.153 / 68.775|296.464 / 37.081|1562.831 / 193.373|651.424 / 70.725|

74 saved 465,792 bytes yet added 29.78% to one-worker medium decode.
Even a single rotation must inspect an older register to decide
whether an ordinary distance moved. Test a reserved range instead.

## 1292 | Reserve a range instead of rotating

[1292](results/1292.csv) uses offset-screen with encode1292.dll 79 120.
1,204 checked round trips. Reserve W codes starting at B. Leave
distances below B unchanged. Shift other ordinary distances up by W.
When a distance of at least 2B + 3 is close to the predictor, use a
reserved code instead. For ordinary matches the inverse no longer
depends on the resolved history. The largest stored distance can
exceed 4 MiB by W. Only restored distances may address source data.
This mapping is injective on canonical outputs. Some code values are
unused. Keep repeat codes separate as before.

Mode 97 dedicates the whole five-extra-bit symbol to distances
−16 through +15 from the second register, B=29 and W=32. Mode 116
uses the first 24 values at B=61, three intervals of −4 through +3
from the second, first and third registers in that order. 97 saved
37,889 B on easy and 10,406 B on medium. 116 saved 24,101 B and
16,301 B. Both improved all 28 screen inputs.

## 1293–1294 | Apply the ordinary correction inside the table

Use the fixed writer and rebuild both default and dynamic offset
decode tables with their regular base values already shifted down by
W for the relevant symbols. Only the reserved values need the prior
distance. Keep the generic inverse for cross-checking, including all
ordinary, boundary and refill reads. Use the same drivers as before
with /DAST_BAND and encode1293.dll encode1294.dll encode1292.dll.
[1293](results/1293.csv) verified 742 guarded streams.
[1294](results/1294.csv) verified 10,512 full-set frame round trips,
peak harness working set 3,606.7 MiB.

| ID | Total bytes | Easy encode 1 / 20 | Easy decode 1 / 20 | Medium encode 1 / 20 | Medium decode 1 / 20 |
|---|---:|---:|---:|---:|---:|
|659|1,493,113,887|566.568 / 60.122|217.355 / 35.978|1308.766 / 166.724|487.104 / 61.564|
|97|1,492,647,561|570.507 / 60.959|229.928 / 35.942|1340.104 / 170.449|504.226 / 61.872|
|116|1,492,705,292|577.383 / 61.647|229.093 / 36.154|1349.256 / 168.023|503.080 / 61.951|

97 saved 341,697 / 123,693 / 1,082 bytes on easy / medium / hard
and grew random by 146 bytes. 144/146 and 146/146 frames improved
on easy and medium respectively. Compared to its own 659 control,
97 cost 2.39% more medium encode time and 3.52% more decode time
on CPU 0. The 20-worker changes were +2.23% and +0.50%, both
with 3/6 wins. Do not time-compare absolute numbers across runs.
The lower relative overhead than 74 includes a change in the map
as well as table correction. The individual effects are not isolated.

## 1295 | Measure the cost of leaving the reserved range empty

Run [offset-control](offset-control.cpp) with encode1295.dll,
encode1293.dll and encode1294.dll. The selectable encoder now has
two negative controls, 121 and 122. They leave the same range empty
and pay for exactly the same one-byte selector. Match decisions,
history and checksums remain unchanged. Check 2,920 restored streams,
compare every promoted result with the integrated fixed writer byte
for byte and verify the lengths against 1294. [Results](results/1295.csv).

| Map | Reserved but unused vs 659 | Using predictions vs unused | Net vs 659 |
|---|---:|---:|---:|
|97, easy|+11,011|−352,708|−341,697|
|97, medium|+15,253|−138,946|−123,693|
|97, all|+26,748|−493,074|−466,326|
|116, easy|+58,927|−274,729|−215,802|
|116, medium|+64,593|−256,116|−191,523|
|116, all|+124,307|−532,902|−408,595|

The whole-symbol reservation in 97 costs much less than leaving a
partial hole in 116. This comparison also changes the base, width
and number of predictors. The unused controls isolate the net effect
of predictions for each map, without claiming an independent effect
of the boundary location. The two control passes are size studies.

### Decision

The best observed size saving is 0.0312% of the four-set compressed
size. 97 lost all three single-worker decode pairs on both timed sets.
Keep the 659 control. Do not ship a private format or spend a new
holdout for this tradeoff. The new format has no untrusted-input
qualification. 1102, 1190 and this experiment now cover three
different offset encodings. Before testing more encodings, measure
how much of the remaining bit budget actually belongs to offsets,
lengths, literals, block headers and normalization metadata on 659.
Use actual encoded section sizes and include raw blocks. Prioritize
sections large enough to justify changing the format.
