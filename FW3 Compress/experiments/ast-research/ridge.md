# Sparse traversal costs, 1415–1429

Local i7-12700H x64, memory-only 4 MiB research frames, pinned
optimized 948 objects, unchanged 659 baseline. No Silesia tuning,
competitor timing, NL Desktop activity or changes to production 1064.
[1414](islands.md) chose the first minimum of a two-byte score in
each 32-position group after 4 KiB without a match. It saved 233,285
bytes across four 610 MB classes. It also incurred extra worker cycles
on 22 hard frames. Keep these two DLLs as independent controls.

## Screens and fixed implementations

* 1415. Sweep 24 policies in one runtime-selectable DLL. 1 is the
  1414 selector, 2 reduces the two AVX2 halves using byte minima and
  PHMINPOSUW, and 3 prepares the following minimum in advance.
  4–5 double or quadruple the bucket size. 6–8 use the first low
  score, falling back to the last position. 9–16 remove the second
  lookup and write in long gaps. 17–24 use both but start at 512.
  1–3 reproduce every compressed byte from 1414. Selecting fewer
  positions has a cost. 64 and 128 positions with minima lost
  70,987 and 410,685 bytes vs 1414. One lookup instead of two lost
  6,852 bytes. None of the shortcuts gave a clear speed advantage
  while keeping the full gain.
* 1416. The old selector feeds the next group through the previous
  winner. In 25–28 the group pointer advances independently by 32
  bytes, even if a lane changes. Carry one bit for a pick of lane 31
  followed by lane 0. A probe must advance at least two positions.
  Test both tags and the repeat offset. On a certain miss publish both
  slots, left before right. On a possible hit return to the regular
  parser without modifying either entry. This also handles equal
  hashes. No reads beyond the block. Alternatives test arithmetic on
  tags and a conditional repeat address. All four reproduce 1414.
  29–32 start at 512. 33–40 substitute 32 or 64 byte cutoffs there.
  The 64-byte versions lost 783,003 bytes vs 1414. Select 25 to
  measure without the experiment switch.
* 1419. 41–44 keep only the primary slot inside the miss loop. 45–48
  keep both. The four onsets in each group are 4096, 2048, 1024 and
  256 literal bytes. 49–64 skip an entire group when the lowest score
  does not fall below 8, 4, 2 or 1. The fastest sparse policy 64
  increased size by 2,134,177 bytes vs 659. Skipping a bucket is
  expensive for coverage. Reject it. Onset 2048 in 46 lost only
  2,986 bytes vs 1414 but did not reduce cycles on the 22 frames.

All screens consume the entire hard class in frame order, including
the 124 frames that did not change in 1414. Time each policy in a
rotation. Discard one warmup, use the remaining trials for screening
only, and restore every candidate with the archived 659 decoder.
Development screens use the sum of per-frame medians. The 22-frame
subset is determined by comparing 1414's warmup to 659. Wall times
in the fixed benchmarks below include all frames.

## 1417–1418 and 1420 | Exact archive preservation

Fixed policy 25. Rotate 659, 1414 and 1417 with a persistent pool.
Single worker pinned to CPU 0, parallel workers OS scheduled. Median
wall ms for encode / restore. One warmup per adapter. Verify each
compressed frame is stable and compare every restored byte. Read
new frames with 659, old frames with the new reader and reject a
modified checksum. The full 1417 output equals 1414 byte for byte.

| Class, workers × rounds | 659 | 1414 | 1417 |
|---|---:|---:|---:|
|Hard 1 × 6|154.646 / 69.412|172.838 / 71.514|163.326 / 70.833|
|Hard 20 × 12|43.347 / 41.474|49.054 / 41.394|45.168 / 41.269|
|Easy 20 × 3|62.343 / 35.610|59.660 / 35.879|64.622 / 35.402|
|Medium 20 × 3|173.517 / 61.142|170.973 / 60.350|176.014 / 60.356|
|Random 20 × 3|28.360 / 28.392|28.361 / 28.518|28.475 / 28.291|
|Extra 1 × 6|79.634 / 31.169|79.528 / 31.480|81.367 / 31.022|
|Extra 20 × 9|14.148 / 5.601|13.916 / 5.786|13.622 / 5.626|

Hard paired median encode change vs 1414 was −5.58% with one worker
(5/6 wins) and −7.60% with 20 (11/12). On the changed frames the
median sum of thread cycles dropped from 1,225.910 to 1,004.252
million with 20 workers. 659 still used 903.403 million. The 36 extra
files total 65,560,547 bytes and exclude earlier holdout hashes.
All three runs include their own decoder. On the extra sample 1417
saves 9,468 bytes vs 659 but loses five of six serial trials to 1414.
The harness peak was 3,619.39 MiB including all three adapters, input,
outputs and references. Checked 14,016 development and 816 extra frame
round trips. 1420 adds 828 guarded encoded samples across nine patterns.
Check 573, 659 and the candidate decoder, output bounds, truncated
streams and altered checksums. Eleven hard and four interleaved lengths
differ from 659.

## 1421–1426 | Separate sparse detection and table working set

1421 combines the earlier [757 history gate](probe-policy.md) and
its AVX2 marker with the new minimum traversal. Candidates 65–96
use 18, 17, 16 and 15 active bits cyclically. In the first eight
of each group of 16, both the preceding block and the cumulative
frame must be at least 75% literals. The next eight use 1414's
low sequence count. In each group of eight the first four use the
regular stride until the new traversal, the next four use the older
757 marker starting at 64 literals. 65–80 switch to the independent
minimum loop at 4 KiB. 81–96 switch at 2 KiB. The frame starts
with a normal block. When indexing fewer slots use the same physical
allocation. The full six-byte verification still applies to every
possible direct match after a table-size change. No new thread or
per-frame allocation. The history gate resets at each frame.

1421 is a single-pass screen after warmup. 69 saved 111,663 bytes
vs 659. On the 22 affected frames it used 150.93 vs 162.00 million
cycles. 70 saved 73,540 bytes with 135.80 million cycles. Both
proceed to fixed builds. Verify all 146 hard lengths against the
screen, then report whole-set times. 69 and 70 differ only in the
number of high hash bits used during sparse searches.

1422 fixes 69 in the DLL. Hard encode medians 659 / 1414 / 1422
were 162.761 / 185.821 / 161.321 ms with one worker, and 44.559 /
47.251 / 47.606 ms with 20 workers. It lost every parallel trial to
659. Changed-frame parallel cycles grew from 932.406 to 1,037.469
million vs 659. The screening speed advantage did not hold.
1423 uses 16 previously unseen VSIX and six CAB packages, excluding
earlier holdout hashes. 43,804,170 bytes became 43,305,587 in all
three adapters. No evidence of improved size there. 1424 passed
828 guarded checks, including 11 changed lengths on each of hard
and interleaved patterns.

1425 fixes policy 70. The active portion of the index shrinks from
1 MiB to 512 KiB without reducing the allocation. On hard, cycles
summed on 22 frames were 944.175 / 1,061.048 / 745.105 million with
20 workers. Whole hard median ms in this comparison, with six serial
and twelve parallel trials after warmup.

| Workers | 659 | 1414 | 1425 |
|---|---:|---:|---:|
|1 encode / restore|164.173 / 71.784|182.802 / 72.104|158.659 / 70.270|
|20 encode / restore|45.170 / 42.331|46.815 / 42.612|42.292 / 42.632|

1425 wins against 659 in 6/6 and 11/12 encodes respectively, saving
73,540 bytes vs 659 but giving up 159,703 bytes vs 1414 on this class.
Its other three class sizes equal 659. 1426 passes 828 guarded checks
with the same changed counts as 1424.

## 1427–1429 | Check against the fast sparse control

Repeat with the archived fixed 757, verifying its binary against
1266. In the same process compare all hard frames with 659 and
1425. Check 1425 lengths against the independent screen. This is
a new comparison of research variants on development data. Each
cell below is a median in ms. The final column is the archive sum
over the 146 independent frames. Do not compare absolute times to
a different run.

| Engine | One worker × 9 encode / restore | 20 workers × 18 encode / restore | Bytes |
|---|---:|---:|---:|
|659|151.456 / 67.146|45.676 / 42.398|594,851,986|
|757|142.782 / 67.459|41.487 / 42.547|594,769,077|
|1425|143.742 / 66.114|42.284 / 42.549|594,778,446|

1425 beats 659 on all 18 parallel trials but beats 757 only twice.
Against 757, 1425 saves 4,686 bytes on eight frames and loses 14,055
on thirteen. Keep 757. 1428 checks 24 fresh files totaling 15,752,348
bytes. All three adapters produced 3,924,782 bytes. Only four frames
are available, so the 20-worker run does not measure saturation.
1429 compares the AVX2 traversal with a scalar implementation adjacent
to protected pages in 798,720 cases. Use a deliberately small 256-slot
table, include tag collisions, last-to-first transitions across groups
and invalid repeat offsets. Compare the returned pointer and every
table slot. All agree. These are controlled regression tests.

## Decision and next experiment

Keep 1417 for the exact 1414 size with faster sparse searches, 757
for speed on this class and 659 for the balanced baseline. No release
or target claim. Across the independently verified frame sizes 1417
beats 757 on 19 hard frames by 152,725 bytes, losing only 2,391 on
three others. There is a real size tradeoff. Avoid another sweep of
bucket widths and offsets. Compare actual retained matches by source
distance and gap age between 757 and 1417. Estimate how much of the
gain comes from repeatable anchor selection versus long-distance
entries that the 256 KiB table could not retain. Count inserted keys,
source reads, uncompressed fallback and entropy costs on all frames.
Only repeat an index study if those observations justify it.

## Reproduction

AST Bench/Temp/research1075 is scratch. Under AST Bench/research1075
each ID contains the corresponding source snapshot, DLLs and commands.
Use the current ridge-check.py on results/ID.csv with results from
1266 and 1414 present. Build the adapter with egID.cmd and the driver
with labID.cmd from the scratch directory. Copy the resulting ridgeN
fw.dll to encodeID.dll before running the driver. Use the optimized
948 objects, pinned zstd checkout and archived DLLs as in islands.md.

* 1415, 1416, 1419, 1421 build selectable policy 0. Run ridge-screen
  with Baseline/03-hard, next659.dll, encode1414.dll, the trial DLL,
  timed rounds and mode list from spec in ridge-check.py. The two
  control IDs are added automatically. Only results from the fixed
  builds support whole-archive speed comparisons.
* 1417, 1422 and 1425 use fixed policies 25, 69 and 70. Run ridge-full
  with Baseline, next659.dll, encode1414.dll, the trial DLL, the ID and
  a byte equality flag (1 for 1417 only). For 1418 and 1423 append
  the verified files in the corresponding hold manifest to the
  commands for 1417 and 1422. Select with orbit-hold.ps1 and
  ridge-hold.ps1 respectively. Fresh manifests exclude earlier hashes.
* 1420, 1424 and 1426 use decode-edge with Baseline, next573.dll,
  next659.dll, the trial DLL and its fixed ID. 1427 uses ridge-duel
  with Baseline next659.dll encode1266.dll encode1425.dll 1425 0.
  For 1428 append the verified hold1428.csv files selected by
  orbit-hold.ps1. 1429 runs ridge-guard with no arguments.
