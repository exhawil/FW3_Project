# Probe placement and sparse history, 1259 onward

Local i7-12700H only. Original [659](decode-cost.md) as control.
Independent 4 MiB in-memory frames, unchanged reader and checksum.
No desktop use, competitor reruns, Silesia changes or production edits.
Research adapters accept trusted input only. Times are ms. Use the
[gap study](gap-lab.md) toolchain, x64 and separate scratch builds.

## 1259. What caused the size win in 687?

[Factorial experiment](results/1259.csv). At a probe P, define a
shift when byte P+7 is zero. For the second lookup and second
insertion the shift moves P+1 to P+2. For the first post-hit
backfill it moves P+2 to P+1. Always take both old entries before
the writes, even when a lookup and insertion choose different
slots. Preserve the original write order, six-byte verification,
recent-distance priority, stride and 17-bit index. All 94 normalized
medium frames, 752 checked round trips. The two endpoints match
the actual fixed 659 and 687 bytes. No timing inference.

| Mode | Shift lookup | Shift insertion | Shift backfill | Bytes vs 659 | Frames smaller |
|---|---|---|---|---:|---:|
|718|No|No|No|0|0|
|719|Yes|No|No|−203,340|88|
|720|No|Yes|No|+144,675|18|
|721|Yes|Yes|No|−391,342|91|
|722|No|No|Yes|+119,899|6|
|723|Yes|No|Yes|+321,551|8|
|724|No|Yes|Yes|−41,969|57|
|725|Yes|Yes|Yes|−462,477|92|

The lookup and insertion interact. With standard backfill the
difference of differences is −332,677 B. With shifted backfill it is
−622,160 B. Changing only the insertion hurts, but adding it to a
shifted lookup saves 188,002 B even before changing backfill.
Consistent sampling of repeated content is valuable. These are whole
parse comparisons, including all downstream decisions.

## 1260. Aligned lookup and insertion

[Screen](results/1260.csv). Same 19 normalized frames and rotation
as 1249, 1,596 byte-checked restores. 726–729 choose a pre-shifted
word, reload at the chosen position, select the hash, or mask two
hashes. All four match 687 byte for byte. None beat 659. Switching
the position on 0 through 3 (731) saved 99,476 B at +3.94% encode
time. Including 255 as well (734) saved 105,470 B at +6.95%.
The two controls already differed by 3.02%. Keep the factorial
finding but do not promote a new normalized policy.

## 1261. Is sparse parallel work stalled at the end?

[Full hard set](results/1261.csv). Fixed 659 vs fixed 715.
9,928 checked round trips, peak process working set 3023.78 MiB.
Use the 22 active hard frames from 1247 for the selected worker
duration sum, within each 610 MB run. Each value is a median.
The worker sum counts concurrent intervals separately. Tail is the
last finish minus the first worker to finish its assigned work.
No hardware cache counters were collected.

| Placement | Encode 659 / 715 | Selected worker sum | Tail | Encode wins |
|---|---:|---:|---:|---:|
|Automatic 20|44.719 / 46.186|362.282 / 383.930|4.062 / 4.053|2/10|
|Physical 14|41.901 / 42.264|212.464 / 208.742|3.836 / 3.928|3/8|
|Pinned 20|45.294 / 49.976|383.986 / 384.967|4.305 / 5.436|0/8|
|CPU 0|154.070 / 150.937|65.495 / 60.432|0 / 0|3/4|

Every last parallel frame came from the 22. In automatic placement
the selected worker sum rose 5.98% while the tail barely changed.
Serial savings disappeared under load. Pinning did not fix the
regression. Change the amount of history touched concurrently before
considering any new placement rule.

## 1262–1263. Working set vs fewer lookups

[Single-core screen](results/1262.csv) as in 1250. All 94 frames
selected by the original audit, 5,264 checked round trips. Apply
changes only within regular sparse blocks selected by 715.
738–741 reduce the active table from 18 to 17, 16, 15 or 14 bits.
The allocated capacity stays at 1 MiB. Every candidate is range
checked and all six source bytes are compared even when a slot
was written at a different table width. 742–745 use one lookup
with 18 to 15 bits. 746–749 omit the second lookup and insertion
only after a long run, retaining the original table. 749 uses
a seven-bit marker after 64 unmatched bytes.

[Concurrent screen](results/1263.csv) runs just the 22 active hard
frames together on 20 automatic and 14 physical workers. Rotate
15 variants in one pool with a step of four over one warmup and
seven trials. Preserve a reference per variant for exact byte
comparison, check sizes against single-core results, restore every
trial and cross-read the final streams with 659. 5,280 checked
round trips. This deliberately concentrates contention.

| Mode | Hard 22 size delta | All 94 delta | Hard 22 CPU 0 | Hard 22 auto 20 |
|---|---:|---:|---:|---:|
|659|0|0|61.973|17.940|
|738|−88,212|+309,451|46.594|13.530|
|739|−72,562|+348,674|46.550|12.793|
|740|−40,605|+382,044|46.741|12.340|
|747|−104,964|−81,553|50.769|16.163|
|749|−85,561|−61,361|45.514|16.433|

Small tables had a larger effect under contention. The previous
block's low sequence count is ambiguous. Long matches can produce
very few sequences too. Requiring a high literal fraction may avoid
switching table size just before a dense block.

## 1264–1265. Select from the actual literal fraction

[1264](results/1264.csv) and [1265](results/1265.csv) use the same
94-frame and concurrent 22-frame screens as 1262 and 1263.
Use the existing literal cursor delta plus trailing literals from
the parser, with no new input scan. All methods reset on each frame
and use the regular parser for the first block. Each group tries
17, 16 or 15 index bits in that order on the sparse path. Keep the
six-bit marker after 64 literal bytes unless otherwise specified.

* 750–752 require at least 75% literals and fewer than one command
  per 128 bytes in the preceding block. 753–755 require 93.75%.
* 756–758 require at least 75% literals in both the preceding
  block and all processed blocks of this frame combined.
* 759–761 require two consecutive blocks with at least 75%
  literals, then use a five-bit marker.

| Mode | Hard 22 bytes vs 659 | All 94 bytes vs 659 | Hard 22 CPU 0 | Hard 22 auto 20 |
|---|---:|---:|---:|---:|
|659|0|0|62.717|18.002|
|751|−70,720|+79,330|46.722|12.498|
|756|−97,497|−97,497|46.435|13.630|
|757|−82,909|−82,909|46.129|12.713|
|758|−52,164|−52,164|45.983|12.146|
|760|−106,469|−98,118|50.755|13.203|

Advance 757. It kept more of the size gain than 758 and was faster
than 756 on 20 workers. The active sparse index is 256 KiB of the
existing 1 MiB allocation. Normalized frames retain 659's parser.
All 7 concurrent encode trials beat both 659 and 715. This screen
omits 124 hard frames and cannot predict the full speedup.

## 1266–1267. Fixed 757

[1266](results/1266.csv) compares the archived 659 to the fixed 757
DLL (1,809,408 B, SHA-256
afbc0c64380f7aa26666afe972cb2981ddfd652bee4f1ee84f21fef215582253).
Peak process working set 3023.21 MiB including harness and both codecs.
10,804 checked round trips. Each set contains 610,000,000 bytes.
The four sets went from 1,493,113,887 to 1,493,030,978 bytes. The
hard set went from 594,851,986 to 594,769,077 B. 16 frames shrank
and 6 grew. All other frame sizes were unchanged.

| Set | Encode ms 659 / 757 | Wins | Decode ms 659 / 757 | Wins |
|---|---:|---:|---:|---:|
|Easy 20|64.682 / 68.403|2/6|37.856 / 37.468|4/6|
|Medium 1|1449.840 / 1432.407|4/4|535.125 / 540.786|1/4|
|Medium 20|179.292 / 179.396|5/10|63.964 / 65.901|3/10|
|Hard 20|46.419 / 42.279|6/6|43.455 / 43.173|3/6|
|Random 20|30.130 / 29.672|4/6|29.298 / 29.465|3/6|

[1267](results/1267.csv) extends the 1253 guarded tests to nine
patterns. Select the first hard frame with an actual length change
for boundary coverage and also interleave its 128 KiB blocks with
the normalized test input. Both new patterns changed 11 lengths.
828 streams, deterministic candidate bytes and full cross-read
through 573, 659 and 757. Reject a modified checksum, truncated
stream and short output in each case. These are targeted checks.

## 1268–1271. Validation and limits

[1268](results/1268.csv) uses an independent [VSIX manifest](results/hold1268.csv).
Select installed Visual Studio packages under ProgramData/Microsoft/VisualStudio/Packages
between 1,500,000 and 10,000,000 bytes inclusive, sorted by full
path, excluding duplicates and previous hold manifest hashes.
Concatenate these 50 files in memory, 218,393,385 B. This set is
now spent. 3,604 checked round trips, peak 1096.77 MiB. Sizes
212,807,036 / 212,806,626 B. Only 410 B saved. [1269](results/1269.csv)
uses the full 610 MB hard input and the same placement sweep. 9,928
round trips, peak 3023.96 MiB. Alternate the two fixed DLLs after a
warmup at each width. No changes to scheduling.

| Input and workers | Encode ms 659 / 757 | Encode wins | Decode ms 659 / 757 | Decode wins |
|---|---:|---:|---:|---:|
|VSIX 20 automatic|12.576 / 12.759|4/10|15.505 / 15.743|6/10|
|VSIX 14 physical|12.781 / 12.164|5/8|15.430 / 15.260|5/8|
|VSIX 20 pinned|13.456 / 13.765|3/8|16.631 / 16.649|2/8|
|VSIX CPU 0|31.976 / 32.783|1/4|22.138 / 25.356|1/4|
|Hard 20 automatic|47.418 / 44.169|10/10|44.346 / 44.545|5/10|
|Hard 14 physical|43.739 / 42.446|7/8|45.547 / 44.652|5/8|
|Hard 20 pinned|48.871 / 43.368|7/8|46.753 / 45.682|5/8|
|Hard CPU 0|174.308 / 164.987|3/4|74.088 / 77.223|1/4|

Automatic 20-worker hard encode improved in all 16 pairs across
1266 and 1269. Median time fell 8.92% and 6.85% respectively. In
1269 the 22 active frames took 370.472 / 272.893 summed worker ms
and the remaining frames took 464.509 / 496.571. Last-finisher
tail went from 4.972 to 4.324 ms. Other sets showed no consistent
speed win. Parallel decode was close on hard, but single-worker
decode regressed 4.23% on hard and 14.54% on VSIX.

[1270](results/1270.csv) checks scalar and AVX2 builds against the
same guarded reference. Each runs 465,450 marker cases for 715 and
757, 43,977 lane choices, and 81 sequences of 32 blocks spanning
the selection threshold with an uneven last block.
[1271](results/1271.csv) rechecks all inputs against each other with
full byte comparisons and cross-decodes. All 438 easy, medium and
random frames matched 659 exactly. Hard differs only in the 22
active frames. The first 52 VSIX frames matched byte for byte.
Only the final 289,577-byte partial frame changed. In 1268 the
median summed CPU 0 decode duration of the identical frames was
21.9105 / 25.0907 ms, and 0.0609 / 0.0614 for the changed frame.
The changed parse cannot explain the observed slowdown by itself.
Build layout, reader performance and system load remain confounded.

## 1272. Separate the reader and the encoded stream

[Crossed reader test](results/1272.csv). Pin CPU 0. Hold the medium
and hard sets separately in memory, share the same physical compressed
buffer for identical outputs and always reuse one output buffer.
Rotate all four stream/reader combinations through four balanced
orders and then reverse the order of the rounds. Exclude one warmup.
Time decode per frame, excluding prefill, byte checks and logging.
10,512 verified decodes, process peak 1259.01 MiB. The timing scope
differs from a complete parallel queue run.

| Frames | 659 / 659 | 659 / 757 | 757 / 659 | 757 / 757 |
|---|---:|---:|---:|---:|
|Medium 146 identical|496.795|494.996|493.370|495.632|
|Hard 124 identical|36.031|35.910|35.417|35.618|
|Hard 22 changed|10.136|10.199|10.207|10.051|

Columns are stream / reader. Values are medians of sums in ms.
On the changed 22, switching only the stream reduced the median
paired time ratio by 0.67% and the thread cycle ratio by 0.48%.
Switching only the reader changed those ratios by −0.43% and +0.19%.
Neither source showed a consistent large slowdown in this test.
The VSIX validation result remains a measured regression. This
experiment does not establish its cause.

## Reproduction and decision

Read [gap-check.py](gap-check.py) with the raw files above. Invoke
py -B gap-check.py results/ID.csv from this directory. Build as for
1235 with -WalkFixed 0 for the selectable DLLs, 757 for encode1266.dll.
The local AST Bench/research1075/ID archives contain the exact
eg and lab command files, code, executables and codec DLLs.
Use Baseline then next659.dll as the first two driver arguments
unless noted. Redirect stdout to results/ID.csv. In the table, files
means absolute paths from the VSIX manifest in listed order.

| Run | Driver | Remaining arguments |
|---|---|---|
|1259|gap-factor|encode1259.dll encode1255.dll|
|1260|gap-screen|encode1260.dll 726 12 encode1255.dll|
|1261|prefix-full with GAP_CANDIDATE=715|encode1252.dll --hard|
|1262,1264|gap-long|encodeID.dll gapID.txt then 738 or 750|
|1263,1265|gap-contention|preceding gap-long DLL, manifest and start ID|
|1266|prefix-full with GAP_CANDIDATE=757|encode1266.dll|
|1267|decode-edge|after Baseline use next573.dll next659.dll encode1266.dll 757|
|1268,1269|prefix-full as 1266|encode1266.dll then --batch files or --hard|
|1270|gap-marker|no arguments, scalar and AVX2 as 1258|
|1271|gap-identity|encode1266.dll files|
|1272|gap-cross|encode1266.dll|

Keep 757 as a sparse research candidate and 659 as the general
reference. The active path only changed 22/584 development frames.
Next measure the opportunity cost of applying a single history size
to the 94 normalized frames by replaying 659 and larger reference
tables per block. Identify where preserving a recently displaced
entry could pay for itself before adding work on every probe. Check
1131 and 1228 to avoid repeating static size sweeps. Do not retune
on the spent VSIX or JAR inputs, extrapolate from the local sparse
result or refresh the competitor baseline.
