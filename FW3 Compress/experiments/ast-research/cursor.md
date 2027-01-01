# Bit positions in the two-lane command stream

1622–1642, research only. RAM frames up to 4 MiB on the local
i7-12700H. The archive I/O layer and preprocessor are outside this
comparison. Use the 1614 copy path throughout. The harness supplies
frame lengths. Sizes include maps, checks, dictionaries, tables and
all payload bytes. No change to the production codec, file format,
desktop or Silesia results.

## Reading from both ends of a field

[1622](results/1622.csv) and [1623](results/1623.csv) feed the
private command encoder from the standard-command 1489 output.
For each section rotate all 17 readers on logical CPU 0. Compare
all 48,295,034 triples per reader with independently assigned ranks.
The first two classes exercise 48,061,252 commands. The 233,782 in
hard are diagnostics only and bypass this path in 1614. All section
byte counts agree with 1517 mode 5. The table shows summed single
pass times in ms including model loading.

|Sweep|Index|Change|Easy|Medium|
|---|---:|---|---:|---:|
|1622|0|1614 reader|96.394|180.319|
|1622|1|Pulse 24704|87.433|169.464|
|1622|5|Read both fields from the low end, extra load above 57 bits|81.436|156.477|
|1622|14|Two ends, plan both lanes, defer distance state mask|81.237|158.682|
|1623|0|1614 reader|97.868|179.483|
|1623|4|Repeat two-end candidate|83.347|164.934|
|1623|7|Also fill slots in descending symbol order|82.223|155.922|
|1623|10|Also scan runs of zero frequencies|81.572|158.109|

Choose 1623 index 7 (3694724). Compute both state transition and
bypass bit counts before moving the cursor. Read transitions at the
current high end and bypass fields starting at the new cursor.
The three bypass fields use at most 16+16+22 bits. Thus an unaligned
eight-byte load covers them without a branch for long commands.
The consumed model header contains 234 frequency codes, each at least
one bit long. The reader explicitly requires enough lookahead for
the low-end load. The usual state, length and end checks still apply.

Fill slots directly from the rightmost interval while reading
frequencies. Require each count to fit and the final unassigned
space to be zero. Intervals use the existing bit-reversal prefix
masks. [1624](results/1624.csv) checks the 32,896 possible nonempty
intervals in each of three alphabets with three-symbol models.
All 98,688 tables match, and both readers reject the one-bit-short
variants. This covers individual intervals, not all joint frequencies.
[1625](results/1625.csv) matches all 584 regenerated packets and
source bytes. The integrated writer remains the original one here.

[1626](results/1626.csv) rotates 1489, 1614 and 1625. The new reader
cuts paired median whole-frame decode time vs 1614 by 2.66% and
1.52% on easy at one and 20 workers, then 2.31% and 0.46% on
medium. Medium still trails 1489 by 4.58% and 3.96%.
[1627](results/1627.csv) shows peak working sets of 604.406 and
886.672 MiB vs 604.398 and 886.273 for 1614. Fresh processes,
including input and output. [1628](results/1628.csv) compares the
two command readers under mutation as well as guarding full frames.
[1629](results/1629.csv), [1630](results/1630.csv) and
[1631](results/1631.csv) sum the median single-worker frame times
on 52 mixed, 30 fresh binary and 50 text files. Decode moves from
72.059 to 70.938, 26.437 to 26.337 and 11.317 to 11.194 ms.
The 30-file encode rises from 76.375 to 81.418 ms, mostly fonts,
despite the unchanged encoding logic. Do not infer small speed
differences from one panel.

## Writing with an absolute bit cursor

The [screen](stage-screen.cpp) reconstructs the actual short length
fields, optional long-length position and explicit distance from
each decoded command. Check all output bytes against a separate
write from the original triples. Rotate 16 methods per section.
Results are single-worker sums in ms, with the same inputs as 1622.

* [1632](results/1632.csv) tried caching the combined residual in
  the eight-byte entry, falling back to the rank for over 32 bits.
  Mode 2 raises medium time from 278.09 to 358.32 ms. Updating the
  history directly from equality flags reduces that cost to 288.91
  ms in mode 3. Even the fastest variant fails to improve on the
  reference consistently. Keep the original two passes.
* [1633](results/1633.csv) splits histogram updates across two,
  four or eight banks with a final reduction. All slow down.
  The fastest banked variant on medium costs 408.89 vs 280.98 ms.
  Branch layout and pressure on the load/store units remain possible
  causes. These measurements do not isolate the cost of reduction.
* [1634](results/1634.csv) replaces the loop-carried byte pointer,
  residual bit count and partial word with an absolute bit cursor.
  Mode 4 keeps a carry in a register, taking 136.802 / 259.522 ms.
  Mode 8 merges the previous partial byte from memory and takes
  135.933 / 258.256. Mode 11 (644) also extracts the low bits of
  the two original 16-bit length fields and takes 135.028 / 255.481
  vs 146.262 / 281.990 ms. This saves 7.68% / 9.40% of command
  write time in that screen. The two variants are close.

For mode 644, clear the first output byte. Emit a zero-extended
payload of at most 56 bits in an eight-byte store at the current
byte, keeping only the low pending bits from the preceding store.
The end of each store includes the new partial byte with cleared
high bits even on a byte boundary. Longer commands take separate
bypass and transition stores. The caller reserves the original
scratch bound before this operation. On the reverse pass the length
class has already been computed from the full length. Literal and
match-base residuals use at most 16 bits and their bases are aligned
to the residual range. Thus a possible extra 65536 does not change
the low bits. The match base excludes the minimum length of three.

## Combined path

[1635](results/1635.csv) uses stage 644 with the 1625 reader.
All 584 packets still match independent reconstruction. Truncated
and digest-corrupted frames fail. The output is 1,486,663,783 bytes
over 2,440,000,000 bytes of input. [1636](results/1636.csv)
compares 1614, 1625 and 1635 in rotating order. One warmup followed
by three single and six parallel rounds per method and class. Both
batch runs (1626 and 1636) check 9,636 warmup and timed restores
each, plus cross-reads. 1636 requires identical bytes for all three
methods. Wall times are medians in ms. Changes are medians of paired
time differences in percent, which can differ from the ratio of the
displayed medians. Wins count 1635 beating 1614.

|610 MB|Workers|Op|1614|1625|1635|vs 1614|Wins|vs 1625|
|---|---:|---|---:|---:|---:|---:|---:|---:|
|Easy|1|Encode|606.314|622.321|588.791|−1.06%|3/3|−3.47%|
|Easy|1|Decode|227.111|218.279|219.857|−3.19%|3/3|−0.11%|
|Easy|20|Encode|67.111|66.540|66.499|−0.65%|4/6|−0.01%|
|Easy|20|Decode|36.703|36.635|36.881|+0.95%|2/6|−0.13%|
|Medium|1|Encode|1567.312|1568.722|1534.374|−2.10%|3/3|−2.58%|
|Medium|1|Decode|573.693|562.368|562.195|−2.00%|2/3|−0.26%|
|Medium|20|Encode|193.127|186.523|184.018|−4.92%|6/6|−1.25%|
|Medium|20|Decode|67.344|67.546|67.983|+0.84%|2/6|+0.21%|

The medium parallel encode win vs 1625 was also 6/6. The smaller
difference relative to that build is a reason to avoid crediting
the entire 4.92% to the writer. Parallel decode is inconclusive.
[1637](results/1637.csv) gives peak working sets of 604.402 and
885.734 MiB vs 604.402 and 885.824 MiB for 1614. These are single
observations. [1638](results/1638.csv) and 1628 each check 768
guarded sections, 3,834 invalid probes, 6,128 flips and 171 frames.
393 digest, tag and length probes on 131 private frames fail.
[1642](results/1642.csv) compares the staged writer against the
original one using buffers against left or right guard pages.
262,529 cases and 2,218,526 commands pass. These include all 131,072
possible values of each individual raw length, sections at maximum
command count and long lengths at varying positions. Some synthetic
sections exceed the decoded block size. This checks symbol coding
only, without issuing match copies.

Additional file panels, one warmup then six measured passes per
frame, summed single-worker frame medians in ms. 1614 and 1635
produce identical packets, including all 25 frames on 24 fresh files.
Disjoint hashes do not rule out related content between samples.

|Panel|Raw bytes|Packed|1614 encode|1635 encode|1614 decode|1635 decode|
|---|---:|---:|---:|---:|---:|---:|
|[1639](results/1639.csv) mixed|108,897,941|28,630,161|209.538|210.352|72.201|70.205|
|[1640](results/1640.csv) DLL and fonts|28,204,992|8,020,137|55.062|54.204|17.560|17.571|
|[1641](results/1641.csv) text|29,213,591|3,210,084|35.293|35.025|11.429|11.251|

Keep 1635 as a speed candidate. Preserve 1614 and 1625. The single
worker improvement is modest and neither metric improves on every
panel. The next structural opportunity is to remove the explicit
sequence store round trip by feeding a private writer directly from
Slot. Count discarded sequences and raw block decisions first.
The Silesia criteria remain unverified for this branch.

## Reproduction

Use the [1614 layout](range.md) and the numbered snapshots in
AST Bench/research1075. The original 1625 snapshot predates changes
to the encoder templates for 1632. Use its br1625.cmd and source
together. DLL SHA-256 values follow.

* 1625 7313BA56C1509CBA19D5B02EEAAD31625B79FE75BC0C1F1163FFE0F8C4D8573F
* 1635 6424B85798787D36332C75AE141E476DA2886CECE659D86E3A42B73B12DB9EAE

Run lab<ID>.cmd with the pinned dependencies. Save driver stdout
to results/<ID>.csv except batch runs which go to <ID>.raw.

* rank1622, rank1623 and rank1632–1634 take Baseline and duo1489.dll.
  rank1624 and rank1642 take no arguments. rank1625 and rank1635
  take Baseline, duo1489.dll and their respective candidate DLLs.
  Verify with `py -B pulse-check.py results/<ID>.csv`.
* 1626–1631 and 1636–1641 follow the batch, memory, guarded and
  three-panel procedure from [range.md](range.md). Triples are
  (1489,1614,1625) and (1614,1625,1635). Guard the final DLL.
  Panels use 659, 1614, then the final DLL. Use manifests
  (1524,1630,1607) and (1524,1640,1607). Check hashes before
  and after. Run `py -B weave-check.py results/<ID>.csv` with
  the raw path appended on batch runs.
