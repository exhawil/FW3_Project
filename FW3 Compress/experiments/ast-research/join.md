# Joining match search and command coding

1587–1608. Local Core i7-12700H, RAM inputs up to 4 MiB, four fixed
610,000,000-byte classes. No changes to production, preprocessor or
file scheduling. The measurements cover the in-memory frame including
maps, digest, tables and any literal dictionary. The harness supplies
frame lengths. Keep the desktop Silesia baselines frozen.

## Establish the actual control

[1589](results/1589.csv) audits the calls before and after replacing
the current FW3 Slot search with Orbit 570. The standard column still
uses the wide literal encoder. Only the match command encoding changes
between columns. The 1587 and 1588 DLLs route test frames by a
thread-local selector. Mask zero reproduces the original 1489 and
1543 frames byte for byte. Mask seven runs the Orbit search on all
three indexed routes, including the 15/13-bit tables on printable
data and 17/13-bit tables elsewhere. Both readers cross-restore with
the earlier version using the same command format. Damaged digest
and truncated packet tests are required to fail.

|Input|Slot standard|Slot private|Orbit standard|Orbit private|
|---|---:|---:|---:|---:|
|Easy|51,287,850|51,153,642|49,882,457|49,817,287|
|Medium|231,380,889|230,656,257|228,701,706|227,970,830|
|Hard|594,851,986|594,851,986|594,732,877|594,732,877|
|Random|610,001,898|610,001,898|610,001,898|610,001,898|
|Total|1,487,522,623|1,486,663,783|1,483,318,938|1,482,522,892|

Both Slot and Orbit are FW3 searches. The 1543 frame path already
invokes Slot on 1,312,274,688 bytes. Of these, 1,220,000,000 bytes
in 292 frames also take the private command route. Another 92,274,688
bytes in 22 hard frames keep standard commands. The rest takes the
sparse path. These are input bytes at the search function, including
blocks later stored raw. Do not mix with [the archive ledger](short.md),
which covers a different engine, frame plan and reference removal.
The integrated pipeline still uses Zstd sequence storage, framing,
length classes, state handling, some literals and block decisions.

[1590](results/1590.csv) independently rebuilds all 584 Orbit private
packets using the matching standard-command streams. The writer and
the integrated DLL agree exactly. In the retained command sections,
matched bytes rise from 1,021,423,412 to 1,029,389,559 while commands
rise from 48,295,034 to 49,883,687. The net private saving vs 1543
is 4,140,891 bytes. The 94 transformed medium frames shrink by
3,683,609 bytes but the other 52 grow by 998,182 bytes.

[1591](results/1591.csv) runs all four configurations in one balanced
rotation. One warmup plus four measured rounds, each with all four
methods, per class and worker count. 11,680 bytewise restores. On
easy the Orbit private encoder takes 15.86% more time than Slot
private at one worker and 17.20% more at 20. Medium costs 48.91%
and 86.44% more. Replacing Slot everywhere fails the speed criterion.

## Eliminate distance reconstruction

Both searches know each actual backward distance. Their original
intermediate stores encode some of them as Zstd repeat codes. The
private writer then has to reconstruct the distances before assigning
its own recent ranks. [1592](results/1592.csv) passes all distances
as explicit offsets on private blocks. Keep the parser's cross-block
history updates. Bind the direct path only to the current sequence
store after alternate parser exits and consume the binding once.
Standard frames keep their existing semantics. No extra arrays and
no format change. [1593](results/1593.csv) matches all 2,336 frame
records in 1589, including cross-reads. Orbit regeneration also matches
every 1590 packet.

[1594](results/1594.csv) uses the same rotation to compare original
and direct versions of each search. Require exact packet equality
for both pairs across worker counts and all rounds. Time changes are
medians of individual paired differences in percent. All 32 paired
encode comparisons favor the direct implementation.

|Class|Workers|Slot encode|Orbit encode|Slot decode|Orbit decode|
|---|---:|---:|---:|---:|---:|
|Easy|1|−4.65%|−5.45%|+0.33%|−0.17%|
|Easy|20|−3.03%|−3.17%|−0.18%|+0.26%|
|Medium|1|−5.11%|−5.76%|−1.20%|+1.82%|
|Medium|20|−3.51%|−2.31%|−0.99%|+0.96%|

## Reject candidates before fetching the source

[1595](results/1595.csv) uses the unused high ten bits of each 32-bit
position to reject unlikely matches. A frame spans at most 2^22
bytes. Each insertion precedes the next lookup, except the same
position in lookahead. Subtract packed positions and require a
nonzero difference strictly smaller than the distance to the window
floor. A tag mismatch differs by at least one frame span before
accounting for positions. A rejected position never produces a
source pointer. Always verify the actual four or eight bytes on a
surviving candidate. Each probe fixes the insertion and extension
order of Orbit. Preserve special handling of the final short literal
and match lengths. All seven modes reproduce 1592 bytes on all
frames, with two passes on easy and medium in opposing orders. These
are diagnostic sums of single-worker frame encode times in ms.

|Mode|Easy pass 1 / 2|Medium pass 1 / 2|
|---|---:|---:|
|0 Original Orbit direct|636.87 / 632.69|2287.19 / 2265.27|
|1 Relative, no tag|651.45 / 657.91|2167.68 / 2139.92|
|2 Low ten bits|586.14 / 583.07|1895.29 / 1876.69|
|3 Mixed ten bits|596.35 / 591.64|1837.08 / 1841.69|
|4 Low bits, early miss|607.72 / 602.63|1962.64 / 1968.33|
|5 Mixed, early miss|607.35 / 610.02|1915.88 / 1919.11|
|6 Conditional verification|604.44 / 599.83|1990.85 / 1983.96|

Mode 2 wins easy. Mode 3 wins medium but still trails the paired Slot
parser in the earlier measurements. No change to the general binary
route based on this screen. Mode 1 is the closest control for tag
cost because the new search also changes short literal writes.

## Fixed candidates

[1596](results/1596.csv) removes the Orbit switch and counters,
retaining direct distances and Slot. All 584 packets match the
independent reconstruction and the 1543 control. [1597](results/1597.csv)
rotates 1489, 1543 and 1596, with one warmup, three single-worker
and six parallel trials. CPU 0 for single, shared work queue for
20. Exact packet comparison between the two private writers.
9,636 bytewise restores plus bidirectional reads. Median times in
ms, percent changes computed on pairs before taking the median.

|Input|Workers|1543 encode|1596 encode|Encode time|Decode time|
|---|---:|---:|---:|---:|---:|
|Easy|1|636.395|605.817|−4.80%|+0.04%|
|Easy|20|68.868|65.614|−3.90%|−0.57%|
|Medium|1|1597.527|1540.669|−3.76%|+0.21%|
|Medium|20|189.906|183.232|−3.12%|−0.61%|

1596 wins all 18 paired encodes. Decode changes are small and mixed.
The standard command control 1489 is still faster on these encode
comparisons by 4.28–8.59% in paired time relative to 1489. On medium,
1596 decode takes 22.35% and 12.70% longer than 1489. [1598](results/1598.csv)
observes medium peak process working set including input. At one
worker 604.402 → 604.398 MiB, at 20 workers 886.105 → 886.355 MiB.
One fresh process per combination, no meaningful difference inferred.
[1599](results/1599.csv) verifies 768 guarded sections and 171 frames.
3,834 required section rejections, 6,128 mutation probes, 393 required
frame rejections. The arbitrary section flips probe bounds only.

[1600](results/1600.csv) replays 52 files, 108,897,941 bytes, 61
frames. Sum the medians of six rotated trials per frame after a
warmup. Encoding falls from 221.583 to 209.374 ms. Decoding goes
from 82.953 to 83.040 ms. [1601](results/1601.csv) tests a new
nonoverlapping 44-file panel, 91,112,287 bytes, 52 frames. Encoding
falls from 193.199 to 182.891 ms and decoding moves from 73.875 to
73.982 ms. All bytes identical to 1543 on both panels.

[1602](results/1602.csv) uses tagged Orbit mode 2 only for private
frames that already chose the printable profile. All other paths
use the 1596 setup. No added training, UI choice or signaling. Check
against actual 1588 or 1596 packets selected independently of the
new parser. 110 frames switch and all 584 match their references.
Easy falls from 51,153,642 to 50,318,991 bytes, saving 834,651.
All other classes match 1543. Total 1,485,829,132 bytes.

[1603](results/1603.csv) repeats the three-way protocol, now rotating
1543, 1596 and 1602. Require 1543 and 1596 packet equality and
bidirectional decoding of 1596 and 1602 packets. Another 9,636
bytewise restores. Median paired time changes for 1602, percent.

|Class|Workers|Encode vs 1543|Decode vs 1543|Encode vs 1596|Decode vs 1596|
|---|---:|---:|---:|---:|---:|
|Easy|1|−1.84|−0.95|+1.73|−1.71|
|Easy|20|−1.66|−1.74|+1.27|−1.06|
|Medium|1|−1.95|+0.60|−0.47|−0.32|
|Medium|20|−4.36|−1.28|+0.77|+1.35|

The easy size win has a cost vs 1596. Only one encode win in three
single-worker comparisons and one in six parallel. Medium never
takes the new text path. Small differences there should not be
credited to the new search. [1604](results/1604.csv) gives medium
peak working set of 604.402 / 885.770 MiB in 1602 at 1 / 20 workers.
[1605](results/1605.csv) repeats the guard tests with the same
counts as 1599.

[1606](results/1606.csv) repeats the 44-file panel against 1596.
Library files account for all 7,037 extra bytes across 91,112,287
input bytes. Five frames shrink, two grow. Times move from 184.367
to 184.979 ms for encoding and from 74.049 to 74.790 ms for decoding.
[1607](results/1607.csv) is a separate 50-file, 51-frame panel with
29,213,591 input bytes of headers, IDL, XML, HTML and JavaScript.
Size falls from 3,210,084 to 3,170,694, a 1.23% reduction. Of the
51 frames, 43 shrink and one grows. Time rises from 36.377 to 37.033
ms for encoding and from 13.240 to 13.264 ms for decoding. All
nonprintable frames must be identical and both cross-reads must work.
The hashes are disjoint from previous file panels. This does not
rule out related content within SDK releases.

[1608](results/1608.csv) checks 264 additional guard-page cases
across six synthetic shapes at fixed boundaries and random lengths.
236 meet the printable and wide selection criteria. All agree with
the appropriate independent encoder. Both decoders return the
original bytes. All 528 altered digest or truncated packets fail.
Coverage is bounded to the tested 4 MiB research interface.

## Decision

Retain 1596 as the private speed control with identical packets.
Retain 1602 as a size candidate and 1543 as the original reference.
Do not ship the research DLLs. The printable threshold alone admits
some binaries that regress. The larger remaining issue is command
decode time vs 1489, particularly on medium input. A next experiment
should isolate the transition lookup and match execution costs
on the 1596 stream, preserving that stream to keep the comparison
independent of search quality. This is not a Silesia result.

## Reproduction

Use the CPU/compiler and pinned library layout in [run.md](run.md).
Preserve the numbered binaries and build commands under AST Bench/
research1075. The selector builds 1587 and 1588 are in the 1589
snapshot. The 1595 snapshot uses the pre-extraction headers from
1594. For each direct DLL use br<ID>.cmd, and for each driver use
lab<ID>.cmd. The DLL SHA-256 values are listed in
[join-hashes.csv](results/join-hashes.csv).

* 1589 runs rank1589 with Baseline followed by DLLs 1489, 1543, 1587
  and 1588. 1593 substitutes 1592 for 1588. 1590 and 1592 take
  Baseline and the DLL pairs (1587,1588) and (1587,1592). 1595 and
  1596 use (1592,1595) and (1489,1596). 1602 takes Baseline plus
  1596, 1588, 1602. 1608 takes those same DLLs without Baseline.
  Save stdout to results/<ID>.csv. Use
  `py -B join-check.py results/<ID>.csv`.
* 1591 and 1594 use batch<ID>.exe with Baseline and the DLL pairs
  (1587,1588) and (1588,1592). Mode IDs 16000–16003 are internal
  arm numbers, not build IDs. Save stdout to <ID>.raw. Append
  the raw path to the verification command above.
* 1597–1601 and 1603–1607 use the batch, memory, guarded and two-panel
  procedure from [run.md](run.md). Batch and memory triples are
  (1489,1543,1596) and (1543,1596,1602). Guard the final DLL.
  Panels use 659, then the last two DLLs in the triple. Verify file
  hashes before and after timing. Use frozen manifests 1524, 1601
  then 1601, 1607. Use `py -B weave-check.py results/<ID>.csv`
  with the raw path appended for the two batch runs.
