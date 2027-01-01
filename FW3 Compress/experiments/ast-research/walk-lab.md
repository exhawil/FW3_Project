# Candidate checks and match boundaries, 1209–1212

All runs local on the i7-12700H. No remote desktop, Silesia runs,
competitor refresh or production change. Preserve 1064, 548 and the
original 573 DLL. No new wire fields. Do not use these adapters for
untrusted input.

## Methods and reproduction

Use the 1184 build parameters with -Segments -StreamGate -ShortParser
573. Add -WalkLab to expose an experiment selector and counters. The
selector is per thread. Only the 573 regular and normalized matchers
are affected. Other routing and sparse/text code remain unchanged.
For 1211 also pass -WalkFixed 620 to build a separate fixed binary
without the exported selector or counter API. Use the 1192 driver
include paths and MSVC flags with /arch:AVX2. Exact build commands,
sources and DLLs for each stage are in AST Bench/research1075 by ID.
The frozen 573 DLL digest is listed in worker-cost.md.

| ID | Build SHA-256 |
|---|---|
|1209|8ca4a94cbe32621689608780224ac682529822013d76b5f924a2a221ef2224a6|
|1210|80659f6fd1b45fb69837c9d956daf668d681d731a416d4e752f502a653c951e7|
|1211|156561f84e4588304a1a29598e3a308b7f4a1801f1158e051d21453c4c257be4|

Run walk-check.exe Baseline next573.dll STUDY FLAG. Save stdout as
walk-FLAG.csv without the two dashes under results/ID. Run walk-check.py
results/ID. For 1209 use --audit, --edge, --screen. For 1210 use
--edge, --guard, --packed. The updated edge test adds a fourth input
pattern in both ranges. The audit counts paired events offline, with
no elapsed-time comparisons. Screens pin CPU 0 and rotate 14 methods
over 35 frames of 4 MiB each, one warmup and seven measured passes.
Time encoding including checksum and address transform. Check packed
bytes against the archived 573 and decode with the archived decoder
outside timing. Match output sizes to 1181. Per screen 3,920 round
trips. Mode 0 loads the archived control and 573 uses the study DLL.

## 1209 | How much work is actually discarded?

[Audit](results/1209/walk-audit.csv) on all four numbered 610 MB inputs.
584 frames agree with 1191. Medium alone has the following distribution.
The source check count excludes the separate recent-distance check.
These are logical comparisons, not hardware cache miss counters.

| Quantity | Regular 6-byte keys | Normalized 7-byte keys |
|---|---:|---:|
| Frames |52|94|
| Paired probes |39,414,418|55,018,878|
| No match |27,637,063|38,686,239|
| Recent distance |3,706,664|5,091,224|
| First slot selected |5,230,132|7,686,168|
| Second slot selected |2,840,559|3,555,247|
| Tag checks |66,185,376|92,169,140|
| Source comparisons |8,119,111|11,304,563|
| Matched within 32 KiB |65.07%|63.20%|
| Both writes to same slot |91,491|183,685|

Roughly 70% of paired probes miss, but only 12.27% of examined tags
reach a source verification. Over 99% of the latter match. No nonzero
stale or non-earlier positions were observed across all sets. This
motivates reducing validation work on actual hits without changing
the sequence of writes. Prior 1108, 1133 and 1158 experiments already
rejected unconditional prefetch, deleting writes and combining tag
rejection. A new experiment needs a distinct mechanism.

[Screen](results/1209/walk-screen.csv). Probe at P requires 12 readable
bytes. The repeat at P+2 can load eight bytes at P+4. Direct matches
at P and P+1 can load from their start +3. These probes overlap verified
bytes and use an ordinary suffix count for a fully equal word. They
avoid a separate tail check in the common path. Additional variants
move the two backfills before literal emission or buffer SeqStore
pointers locally. All preserve the same previous contents for both
slots, including aliases.

| Mode | Change | Medium ms |
|---|---|---:|
|0 / 573|Frozen / in-study control|149.687 / 146.584|
|605 / 606 / 607|Overlap repeat / direct / both|150.683 / 147.384 / 148.981|
|608 / 609|Local cursor / plus both overlaps|148.438 / 150.909|
|610 / 611|Reuse preceding byte / plus overlaps|149.208 / 150.962|
|612 / 613|Earlier backfill / plus overlaps|146.668 / 151.146|
|614|Skip zero-length chain copies|148.057|
|615 / 616|Local cursor and early backfill / plus overlaps and chain skip|146.236 / 149.556|

615 won only 8/16 medium frames. The difference between compiled
controls exceeded its advantage. Reject this family. The original
[guard test](results/1209/walk-edge.csv) covered 162 lengths and patterns.

## 1210 | Put occupancy in the tag

The table is cleared per frame. An eligible frame has at most 2^22
bytes, with its prefix beginning at the frame. A miss advances at
least two positions. Each hit consumes at least six bytes from the
probe. The two backfills are strictly earlier than the next probe.
Both entries are captured before either write, so all committed
entries used by the next pair are earlier. Guard the frame conditions
before using the new layouts. Never share slots between modes.

620 uses a zero-based 22-bit frame offset, an occupancy bit in bit 22,
and nine high tag bits. The occupied tag cannot match an empty slot.
For 285 and 290 the 18-bit bucket and remaining nine tag bits give
the top 27 bits of the 48- or 56-bit product. Equal low 32 input bits
give equal low 32 product bits. Together these cover every bit of the
product. The pinned odd multiplier is invertible modulo the power of
two, so a four-byte comparison after a tag hit establishes equality
of the entire key. This argument only applies to these specific
index layouts. The high-marker variants instead verify the full key.

[Screen](results/1210/walk-packed.csv). Sums of frame medians in ms.

| Mode | Change | Medium ms | Wins vs 573 |
|---|---|---:|---:|
|0 / 573|Frozen / in-study|150.652 / 151.229|10 / –|
|617 / 618|Drop upper test / check whole entry nonzero|154.138 / 183.257|5 / 0|
|619 / 620|Occupied tag, full / four-byte compare|150.166 / 149.131|11 / 11|
|621 / 622|Tag below offset, full / four-byte|153.779 / 152.273|6 / 9|
|623 / 624|Low tag with eager source loads|151.919 / 151.270|10 / 9|
|625 / 626|Highest bit marks occupancy / also reuse repeat word|151.080 / 155.120|10 / 3|
|627 / 628|High marker with eager loads / also reuse repeat word|149.438 / 155.948|10 / 4|

The [first](results/1210/walk-edge.csv) and [second](results/1210/walk-guard.csv)
candidate groups each passed 216 cases with a no-access page immediately
following the input. The fourth pattern is the 1181 medium sample 4.
36 guarded cases exercised the normalized parser. Other cases include
very short inputs, long matches and incompressible tails. Select 620
for a separately compiled check. Do not attribute the difference to
a single instruction or generalize across microarchitectures.

## 1211 | Independent build and actual worker queue

stream-check.exe --cutoff next573.dll next620.dll matched 44 compressed
buffers, 88 cross-decodes and 44 altered-checksum rejections. Run
pool-trace.exe W Baseline next573.dll next620.dll at [one](results/1211/w1.csv)
and [twenty](results/1211/w20.csv) workers, followed by pool-trace.py
results/1211 2. Same three input layouts as 1184. All 6,944 restored
frames matched and packed bytes agreed. Warm median ms of six alternating
pairs. Wins refer to encoding. Peak working sets including all buffers
and both codecs were 2,063.95 and 2,271.78 MiB.

| Workers | Batch | 573 encode | 620 encode | Wins | 573 decode | 620 decode |
|---|---|---:|---:|---:|---:|---:|
|1|Mixed|255.340|259.666|4/6|96.730|98.147|
|1|Short|494.574|495.859|3/6|181.661|186.639|
|1|Medium|1415.866|1385.211|5/6|550.238|548.553|
|20|Mixed|40.061|39.563|3/6|17.607|17.842|
|20|Short|75.397|75.850|2/6|22.229|22.294|
|20|Medium|205.604|208.585|3/6|67.597|66.598|

On medium the single-worker encode median fell 2.17% and total worker
cycles fell from 3,613 to 3,551 million. At twenty the median rose
1.45% and cycles rose from 10,048 to 10,331 million. There is no
consistent parallel win. The decoder algorithm is unchanged.

## 1212 | Independent inputs and full byte checks

Run walk-final.exe Baseline next573.dll next620.dll followed by the eight
paths in [manifest order](results/hold1212.csv). Use Windows/Fonts
for the font and System32 for the DLLs. Run walk-final.py
[results/1212.csv](results/1212.csv). For all 584 development frames
perform one paired correctness pass. Both totals are 1,493,502,341 B
from 2.44 GB. For the 19 additional frames use a warmup and eight
alternating pairs. For all 755 pairs compare compressed bytes, restore
in both directions and reject a modified digest. All checks passed.

The new inputs total 58,630,916 B. Sum of frame medians went from
150.950 to 150.126 ms, a 0.55% reduction, 87/152 paired wins. Seven
files improved slightly, D3DCompiler_47.dll took 0.45% more time.
This small result does not establish a broad advantage. These inputs
are now spent.

## Decision

Keep 573 and retain 620 as a research candidate. Neither the packed
size nor the frozen Silesia target changed. Parallel gains require more
than candidate validation alone. Next quantify writes and source checks
per matched byte across the same physical core with and without its
sibling active. Use per-core matched work and sustained cycles alongside
wall time before choosing a table or changing worker scheduling.
