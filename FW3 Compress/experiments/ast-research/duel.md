# Two-way length choice and adjacent probability coding

1705–1723. Local Core i7-12700H and Clang x64. Same four 610 MB
classes and 4 MiB RAM frames as [Tier](tier.md). All packet sizes
include the maps, digest, headers and any embedded dictionary. Frame
lengths are supplied by the harness. No shipping or Silesia changes,
no remote or competitor runs. Preserve 1682, 1694 and all new DLLs.

## First bound the potential of a selector

[1705](results/1705.csv) compares 1682 and 1694 over the two classes
with private commands. Both frame streams restore bytewise. Rebuild the
same commands from 1489, replay the two ANS lanes, verify terminal
states and check all lengths, offsets and total bits. Include actual
header bits, bypass bits, stop and byte padding. The 11,467 sections
include 48,061,252 commands. Delta means 1694 minus 1682. The oracle
picks the smaller section with free signaling, unchanged blocks and
no extra computation. The extra column is how much more it can save
over the new layout alone.

|Class|Sections|1694 delta B|Oracle delta B|Extra B|Larger sections|
|---|---:|---:|---:|---:|---:|
|Easy|5,194|−14,203|−28,807|14,604|1,069|
|Medium|6,273|−89,324|−109,742|20,418|724|
|Mixed|1,070|+2,074|−11,063|13,137|365|
|Mixed .lib subset|606|+6,463|−4,559|11,022|283|
|Binary replay, paired only|1,017|−15,939|−19,190|3,251|161|
|Text|254|−14|−903|889|88|

The first file audit failed on one Git executable frame. Inferring
both partitions from 1489 assumes the same block decisions.
[1706](results/1706.csv) instead decodes the actual 1682 and 1694
commands and matches equal intervals with identical sequences. Verify
both regenerated sections bytewise and all frame deltas against prior
results. File 13, frame 1 of manifest 1700 has 41 paired sections
out of 42 and 43. Its unmatched contribution of −1,615 bytes is
recorded separately (part −2). The whole panel delta is −17,554.
Part −1 is a frame marker, including for frames without commands.
The oracle excludes the unmatched remainder.

On the .lib subset the match frequency headers save 4,074 bytes
and match ANS saves 53,857. The length residuals grow by 65,963.
The net match cost is about +8,032. Gap headers, ANS and bypass
change by −412, −3,673, +2,528 and padding by −14 (rounded).
This is a mismatch between class widths and the actual lengths.
The additional 35,022 bytes available across both RAM sets would
not justify a second encoder pass. Explore the seven frequency
headers themselves, which cost about 1.35 MB.

## Header experiments

[1707](results/1707.csv) checks every normalized frequency against
its backward stream. For each table position choose an Exp-Golomb
order 0–7 minimizing summed length on even frames only. The order
strings in duel-order.hpp are the resulting comparison model.
They are absent from the integrated method. For frequency f at
order k, write x = f + 2^k in 2 bit_width(x) − 1 − k bits.
An odd mode omits frequency zero **by index**, irrespective of its
value. Recover it as 256 minus the sum of higher indexed frequencies.
This needs no transmitted peak index and supports a zero remainder.
Compare [1561](pulse.md), which removed the largest frequency.

[1708](results/1708.csv) serializes 16 candidate headers. Preserve the
exact payload, count sentinel and padding, read the new frequencies
and regenerate the original sections bytewise. The control matches
1693 mode 10 frame by frame. The timings include payload copying and
are only a screen. Let p be floor(log2(1 + frequency of the next
higher symbol)), zero at the top. This count is already available in
descending order. Let k be the trained per-position order.

|Mode|Order|Even easy B|Odd easy B|Even medium B|Odd medium B|Total B|Smaller sections|
|---|---|---:|---:|---:|---:|---:|---:|
|1|0|−17,139|−16,647|−21,973|−21,349|−77,108|11,467|
|2|k, no omission|−29,972|−30,547|−56,032|−54,575|−171,126|10,222|
|3|k|−42,743|−42,943|−71,128|−69,279|−226,093|10,491|
|11|p|−51,697|−51,332|−70,312|−68,993|−242,334|11,327|
|13|floor((k+p)/2)|−49,800|−49,551|−72,037|−70,296|−241,684|10,865|
|15|floor((2k+p+1)/3)|−47,641|−47,675|−74,484|−72,573|−242,373|10,661|

Mode 15 saves just 39 additional bytes across 1.22 GB, uses a trained
table and reduces fewer sections. Choose 11. Modes 4/5 reduce k by
one where positive, 6/7 cap it at two, 8/9 suppress order one. Even
modes keep all frequencies. The training/odd split is a development
test only. No input identity, extension or per-corpus rule is needed
by the selected writer.

## Integrated checks

[1709](results/1709.csv) implements mode 11 inside the frequency
normalizer and descending tANS reader. [1710](results/1710.csv)
skips the initial zero run and transfers header data in 56-bit
chunks. Tags 236/237 are research only. The two methods share one
format. Both restore all 584 frames bytewise, reject a changed digest
and truncation, and match independent command reconstruction from 1489.
Check each frame delta against 1708. The change moves no command,
literal or reference boundary on the fixed sets.

|Class|1682 B|1694 B|1709 / 1710 B|
|---|---:|---:|---:|
|Easy|51,093,469|51,079,266|50,976,237|
|Medium|230,540,768|230,451,444|230,312,139|
|Hard|594,851,986|594,851,986|594,851,986|
|Random|610,001,898|610,001,898|610,001,898|
|Total|1,486,488,121|1,486,384,594|1,486,142,260|

[1711](results/1711.csv) rotates three arms with one warmup, three
single and six parallel rounds. 9,636 own restores including warmups,
plus cross-reads of the two candidates. Check tag incompatibility
both ways on private packets. Times are medians in ms. Relative changes
are medians of paired time ratios and need not equal ratios of medians.

|Class|Workers|Operation|1694|1709|1710|1709 vs 1694|Wins|
|---|---:|---|---:|---:|---:|---:|---:|
|Easy|1|Encode|583.539|583.142|592.663|−0.07%|2/3|
|Easy|1|Decode|209.341|206.956|208.468|−1.14%|3/3|
|Easy|20|Encode|67.347|65.370|68.159|−1.84%|5/6|
|Easy|20|Decode|36.807|36.196|36.400|−0.46%|3/6|
|Medium|1|Encode|1488.762|1492.728|1495.866|+0.17%|1/3|
|Medium|1|Decode|556.644|542.384|539.599|−3.09%|2/3|
|Medium|20|Encode|183.509|183.316|182.940|−0.60%|4/6|
|Medium|20|Decode|66.653|67.245|66.848|+0.89%|1/6|

[1712](results/1712.csv) peak process working sets including medium
data are 604.156 / 604.164 / 604.168 MiB single and 882.027 /
881.949 / 881.656 MiB parallel. [1713](results/1713.csv) verifies
768 guarded streams, 3,834 invalid section probes, 6,128 mutations
using two independent readers, 171 guarded frames and 393 deliberate
frame errors.

## Held files

Check SHA-256 before and after. Sum the medians of six rotated passes
per frame after warmup. Times are encode / decode in ms. Both candidates
give identical bytes. All 211 frames shrink vs 1694.

|Run|Frames|Delta B|1694|1709|1710|
|---|---:|---:|---:|---:|---:|
|[1714](results/1714.csv) mixed|61|−21,855|206.036 / 70.851|205.638 / 70.589|207.228 / 70.251|
|[1715](results/1715.csv) binaries|55|−22,108|232.350 / 85.324|233.041 / 84.710|235.382 / 84.728|
|[1716](results/1716.csv) text|51|−5,232|34.940 / 11.484|34.909 / 11.449|35.608 / 11.394|
|[1717](results/1717.csv) fresh|44|−7,980|91.835 / 31.523|88.313 / 31.424|91.322 / 31.434|

[1717](results/hold1717.csv) contains 43 new DLLs, 36,959,488 bytes,
with no SHA-256 overlap with prior hold panels. Related binaries may
still exist. The first three panels were previously used. Match by
file and frame with 1699–1701 mode 0 for the comparison to 1682.
The mixed, binary and text deltas are −19,781, −39,662 and −5,246 B.
The 20 .lib frames save 11,178 B vs 1694. They now save 4,715 B vs
1682 in aggregate, but only 15 shrink and a frame grows by up to 598 B.

## Bounds and paired timing

[1718](results/1718.csv) checks all 131,072 lengths in three contexts
and 18,834 writes with ample, exact and one-byte-short capacity.
[1719](results/1719.csv) verifies 714 guarded frame/capacity cases
between 1709 and 1710. 453 packets use private commands and 71
capacity requests return zero. [1721](results/1721.csv) exercises
all ordered pairs of adjacent frequencies with sum at most 256
for each of the three alphabet sizes. Compare the normalized
header against the independent writer, then compare all 25,461,504
resulting tANS entries between the scalar and fast readers. Reject
99,459 one-bit truncations and 768 cases with a sum of 257.

[1720](results/1720.csv) rotates 1694/1709/1710 per frame through
all six orders on CPU 0. Use the [1692 protocol](ticket.md) with
separate references for the two formats. Check all 6,132 pack and
restore pairs including warmup. Median paired percent time changes
vs 1694, with thread cycle changes for the same rounds.

|Class|Operation|1709 wall|1709 cycles|1710 wall|1710 cycles|
|---|---|---:|---:|---:|---:|
|Easy|Encode|−0.38|+0.04|+0.94|+1.07|
|Easy|Decode|−1.51|−1.07|−1.56|−1.52|
|Medium|Encode|+0.53|+0.80|+1.83|+2.12|
|Medium|Decode|−0.51|−0.54|−1.16|−1.25|

Retire the 1710 writer. Its last eight-byte load could include
uninitialized padding in the local header buffer even though those
bits were subsequently masked. [1722](results/1722.csv) explicitly
materializes the pending bits plus zero padding and combines the
tail in one append. The scratch bound uses at most 17 bits per
frequency. Up to 56 bits fit alongside seven pending bits.
The updated writer matches every 1709 frame. [1723](results/1723.csv)
repeats all 714 capacity probes with 1709 and 1722. [1724](results/1724.csv)
repeats the paired timing protocol with 1722 in the third position.

|Class|Operation|1709 wall|1709 cycles|1722 wall|1722 cycles|
|---|---|---:|---:|---:|---:|
|Easy|Encode|+0.28|+0.22|+0.52|+0.52|
|Easy|Decode|−0.82|−1.03|−1.20|−1.17|
|Medium|Encode|−0.03|+0.09|+0.41|+0.29|
|Medium|Decode|−1.02|−0.41|−1.71|−1.04|

Both 1709 and 1722 take fewer decode thread cycles than 1694 in
all twelve comparisons in 1724. Encode gains are inconsistent.
Keep 1709 as the smaller-format control. Preserve 1722 for its
decoder. Its paired timings do not establish parallel behavior.
Next isolate the leading zero skip without changing the 1709
encoder. The remaining size gap needs a separate investigation of
match selection and literal coding. The net saving over 1694 is
0.086% on the two affected RAM classes, so metadata alone is
unlikely to settle the Silesia objective.

## Reproduction

Use [run.md](run.md), Baseline and the matching per-ID snapshot
under AST Bench/research1075. In particular 1705 and 1706 use
different revisions of duel-cost.cpp. The 1710 and 1722 writer
snapshots differ. Preserve each revision and the original br<ID>.cmd.
SHA-256 follows.

* 1709 86CCF733DB9F4395954BB9ABF7B76FDD01282EBB2DFE87698D1814F8EC66D1DE
* 1710 8F73CCF0FB4C3FF5EA046C28969779B7F47CBC8AAA3D5B62D14DE3B34F9D225C
* 1722 2E599658E2F70B2D1BA4EFFC0EEA9FC9C9D98464C6C3F563C41F685F0E84526A

Use lab<ID>.cmd then rank<ID>.exe. Save stdout as results/<ID>.csv.

* 1705 takes DLLs 1489, 1682, 1694 then Baseline. 1706 uses the
  same DLL argument order, followed by the group number and all
  files from its manifest. Run 3/1524, 4/1700, 5/1607 in order
  and keep just one CSV header. Check hashes before and after.
* 1707–1708 take Baseline and 1489. 1709–1710 and 1722 take
  Baseline, 1489 and their own DLL. 1718 and 1721 have no arguments.
  1719 takes 1709 and 1710. 1723 takes 1709 and 1722. Verify all
  these and 1705–1706 via `py -B duel-check.py results/<ID>.csv`.
* For 1711–1717 use [join.md](join.md) with 1694, 1709, 1710,
  manifests 1524, 1700, 1607, 1717 and weave-check.py.
  Append the raw file path for 1711.
* 1720 takes Baseline and 1694, 1709, 1710. 1724 uses 1722 last.
  Verify both via ticket-check.py.
