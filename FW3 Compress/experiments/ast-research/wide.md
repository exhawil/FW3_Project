# Joint Huffman decoding and the 320-symbol literal coder

Experiments 1450 onward. Local i7-12700H only. Use the original
610,000,000-byte medium set of 1,000 files concatenated in numerical
order. In-memory 4 MiB frames with external boundaries. No Silesia
selection or competitor timing, desktop activity, production or
installer changes. The layouts are private to the lab. They preserve
the existing parser, sequence coding, raw-block fallback, address
restoration and checksum. Only literal coding changes. All comparisons
include the actual compressed bytes including model, tables and lanes.
These tests are on trusted inputs. They do not certify untrusted archive
handling.

## 1450. Inventory

Encode with the archived 1447 sample-trained dictionary (mode 912)
and verify the original after decode. Independently parse the wire
sections and reconcile all 146 frames with 1447, including the trailer.
Of 6,287 blocks, 11 used outer fallback, 31 had raw tokens and 6,245
used Huffman tokens. Huffman covers 168,813,392 of 168,814,531 tokens
(99.9993%). There are 15,623,055 escape bytes and 15,795,892 pair
codes inside the Huffman group. The escape stream alone takes
11,742,840 payload bytes. Lookups can expand a pair without depending
on earlier output, but the escape cursor must remain synchronized.

## 1451 and 1454. Interleave the streams

Method 215 transposes token indices before compressing the four
Huffman lanes. Each simultaneous group of four symbols is contiguous
in the original order. With N tokens and stride ceil(N/4), the fourth
lane contains R = N − 3 × stride symbols. Transpose R groups of four,
then stride − R groups of three. The stock raw fallback keeps original
order. No lane metadata beyond the existing jump lengths. Split
points change bit padding. Packed size rises only 71 bytes to
232,920,384 across all 146 frames.

The control uses the normal Huffman reader, explicitly undoes the
transpose and runs kernel 4. New readers use the Huffman weights to
construct an 11-bit table containing the original bytes, output
increment, escape increment and consumed bits. Consume four lanes
of the backward bitstream in parallel, refill every 1, 3, 4 or 5
groups and check exact termination and escape consumption. An initial
tree byte and six jump bytes precede the first stream, sufficient to
read a final partial word. Only the valid high bits are consumed.
At most eight bytes are emitted per group. Modes 5–7 use a branch
for each escape. No per-command or per-lane output offset is stored.

|1451 reader|1 worker ms|20 workers ms|
|---|---:|---:|
|Control|609.225|68.464|
|1 group|645.342|73.967|
|3 groups|611.686|72.782|
|4 groups|611.478|71.893|
|5 groups|631.246|72.721|
|3 groups, branch|694.035|75.361|
|4 groups, branch|702.892|75.026|
|5 groups, branch|688.625|74.585|

14,016 verified restores plus 1,168 checksum failures. Peak working
set 2,089.82 MiB for the entire harness. In 1454 compare mode 3 in
a shared rotation with 659 and the archived 1448 kernel 4 on method
214. Single decode 484.444 / 595.564 / 619.879 ms. Parallel decode
60.008 / 68.279 / 73.797 ms. Encode medians 1321.210 / 1771.949 /
1718.396 and 163.386 / 206.092 / 213.583 ms. No compelling gain.
Keep the interleaving principle and remove the escape stream itself.

## 1452. Replace the 256-symbol alphabet

[duo-wide.hpp](duo-wide.hpp) implements a standalone little-endian
C++ literal coder. Method 216 keeps 256 one-byte symbols plus 64
direct pair symbols. The same sampled model as 1447 supplies a
128-byte trailer. No displaced singles or second Huffman stream.
Construct a tree from two sorted queues, clip to 11 bits, correct
excess table cells by splitting shorter leaves and retiring maximum
length leaves, then assign canonical codes. The reader rejects lengths
over 11 and incomplete or oversubscribed tables. This is a heuristic
for limiting length, not a claim of optimality.

Each literal section starts with a three-byte length. The high bit
signals raw bytes. A coded section adds a three-byte symbol count,
160 bytes of nibble lengths, four 16-bit stream lengths and four
reverse streams with a stop bit each. Write every fourth symbol into
the same stream without a transpose buffer. One reader table entry
gives the consumed bits and one or two complete original bytes.
Read four streams in parallel. Up to five rounds fit in one 64-bit
load per stream. Validate every final bit position and the total
output count. The caller reserves space for two bytes per symbol
including speculative word stores and the decoder's tail padding.
Use raw literals when the code would be larger.

Guard-page checks cover 3,640 inputs including empty and 128 KiB
blocks, constants, alternating, periodic, geometric, noisy and
changing alphabets. 1,098 used the coded path. All five readers
matched every original (18,200 comparisons). Require 16,816 failures
for truncated or malformed sections and reject 3,640 short writes.

## 1453, 1455–1459. Why is the writer slow?

The baseline 320-symbol method shrinks all 146 frames vs 659 to
233,015,853 bytes, 3,683,269 fewer. This is 95,540 bytes larger than
the 214 dictionary. The integrated reader wins all three single and
six parallel pairs vs 1448. Compression is expensive.

1455 rebuilds 184,610,496 literal bytes from 6,276 stored method 214
sections. Use their dictionary pairs to test eight writers. Unused
model slots can map to zero. This measures the same work across
writers, not necessarily the exact live sequence of 216 blocks.
Check the scalar round trip and require exact bytes from every
variant. 150,624 comparisons per build. Mask bit 1 packs four codes
as two independent pairs. Bit 2 buckets frequencies below 256 and
sorts only the remainder. Bit 4 reads eight overlapping dictionary
keys and resolves conflicts left to right. Bit 8 keeps the common
next input position independent of a dictionary hit. The Clang
build has a compiler-only barrier on hits. No machine instruction
is requested by that barrier.

|Writer|1455 MSVC ms|1459 Clang ms|
|---|---:|---:|
|0|545.06|874.09|
|1|359.67|765.54|
|3|374.17|751.37|
|5|445.87|386.94|
|7|424.18|371.49|
|8|—|467.76|
|9|—|360.47|
|11|—|351.29|

Two timed sums averaged after a warmup on CPU 0. MSVC made variant
1 look particularly good. The engine uses Clang and full LTO.
The first Clang driver link failed in the NDK wrapper. Compile its
object with clang-cl targeting x64 Windows and link via the VS linker.
The driver is a screen without whole-engine LTO. Check fixed adapters
before drawing conclusions.

1458 times variant 1 in the actual adapter. Reproduce the archived
1452 bytes exactly on every trial. Single-core median of three sums
after warmup, 1,168 frame restores including 659. Measured in ms.

|Stage|Time|
|---|---:|
|659 encode / decode|1316.887 / 481.379|
|Instrumented wide encode / decode|2072.313 / 495.143|
|Train dictionary|45.623|
|Write literals overall|851.811|
|Scan for pairs|694.453|
|Build codes|68.915|
|Emit bits|83.149|
|Read literals overall|146.225|
|Build decode table and open lanes|14.056|
|Decode and expand|131.671|

Nested costs overlap totals. The scan dominates the writer. All
6,287 attempted blocks visit it, including later raw fallback. The
decoder opens 6,278 literal sections. This motivated the rare-hit
branch on the native build instead of more bit packing.

## 1453, 1456 and 1460. End-to-end in memory

Each row shows medians in ms, with encode / decode in each cell.
Rotate all three methods after one warmup. Use three trials on CPU 0
and six with 20 workers. Check all restored bytes outside timing.
There are 4,818 frame restores per experiment including warmup.

|Run and workers|659|1448|216|
|---|---:|---:|---:|
|1453, 1|1413.849 / 499.999|1783.044 / 609.373|2308.623 / 519.992|
|1453, 20|165.519 / 61.464|212.522 / 69.984|302.133 / 64.325|
|1456, 1|1315.618 / 490.086|1728.236 / 596.056|2112.635 / 510.544|
|1456, 20|162.669 / 60.030|205.843 / 67.981|227.862 / 62.125|
|1460, 1|1347.829 / 500.462|1810.785 / 608.872|1749.533 / 518.672|
|1460, 20|160.960 / 59.962|206.259 / 69.412|221.094 / 63.535|

Sizes are 236,699,122 / 232,920,313 / 233,015,853 bytes across
all three runs. Writer variants 0, 1 and 11 give identical per-frame
sizes. Only 9 of 146 wide frames beat 1448 on size. In 1460 the
median of paired time changes vs 1448 is −3.74% / −15.06% single
and +8.01% / −8.18% parallel. All three and all six pairs agree on
direction. Against 659, +29.36% / +4.16% and +38.25% / +5.52%.
These are ratios within trials, distinct from ratios of the medians
above. Peak working set 2,882.55 MiB in 1460 includes the harness,
all three engines and buffers. No per-codec memory ranking.

## 1457, 1461 and 1462. Independent checks

1461 repeats the guard tests with the optimized writer. Require byte
identity with the original encoder. The same counts as 1452 pass.
For the two file panels exclude earlier manifest hashes. On CPU 0
rotate three methods for one warmup and six timed repeats per frame,
compare the two wide outputs byte for byte and verify all restores.
Each panel has 504 restores. Times below sum frame medians in ms.

|Run|Original bytes|659|Earlier wide|Later wide|
|---|---:|---:|---:|---:|
|1457|16,972,386|20.341 / 8.428|1452 35.708 / 8.633|1456 33.389 / 8.572|
|1462|17,090,999|20.888 / 8.703|1456 35.454 / 8.787|1460 30.538 / 8.827|

In 1457 the 12 DLLs shrink from 2,498,935 to 2,450,312 bytes and
the 12 headers grow from 517,467 to 523,953. In 1462 the 12 DLLs
shrink from 2,795,074 to 2,741,024 bytes and the 12 headers grow
from 556,726 to 563,269. Every file in each group agrees on direction.
The new writer retains the same bytes and saves 13.87% encode time
vs 1456 on the second panel. Both panels are narrow and cannot
establish a general content rule.

## 1463. What fraction does the new coder handle?

Build 1460 with DUO_CLOCK. On each of four passes compare every
compressed frame against uninstrumented 1460 and every restored byte
against input for both 659 and the instrumented writer. All 1,168
restores pass. Count bytes on read, so attempted blocks discarded by
the outer fallback cannot inflate coverage.

|Component|Bytes|Share of compressed bytes|
|---|---:|---:|
|Coded 320-symbol sections including local headers|148,475,110|63.71889%|
|Raw literal sections including their length|6,950,064|2.98266%|
|Pair dictionary trailers|18,688|0.00802%|
|All other bytes|77,571,991|33.29043%|
|Total|233,015,853|100%|

The coded sections represent 177,757,514 input bytes (29.14% of
the corpus) in 161,977,950 symbols, including 15,779,564 pairs.
For three timed runs the median within-run share of training plus
literal writing is 29.228% of encoding. Reading literal sections
takes 30.364% of decode time. These include raw handling and clock
overhead. The scan fell from 694.453 ms in 1458 to 324.270 ms here
in separate runs. This is a stage profile, not a paired speedup claim.

The 63.72% figure describes output layout in a private adapter on
one corpus. It does not establish percentage of code ownership,
novelty or savings. The input to this stage depends on the LZ parse.
Other stages include FW3 logic as well as upstream Zstd machinery.
The release engine's dispatch is in [engine.cpp](../ast-engine/engine.cpp).

## Replay and decision

Use the pinned dependencies and controls in [duo.md](duo.md).
The numbered evidence folders under FW3 Data/FW3 Compress/AST Bench/
research1075 contain snapshots, build commands and CSVs. Paths in
the commands are local. From scratch, create a duo<ID> directory and
copy codecs.h into it before running br<ID>.cmd. Copy duo.dll out as
duo<ID>.dll. Run lab<ID>.cmd from the scratch root. Use the matching
snapshot for each driver, especially the old 1458 CSV schema.

* 1450, 1455, 1459 use duo-inventory.cpp with Baseline and duo1447.dll.
* 1451 uses duo-read.cpp with Baseline and duo1451.dll twice.
* 1452 and 1461 run wide-guard.cpp with no arguments.
* 1453, 1454, 1456, 1460 use wide-full.cpp with Baseline, next659.dll,
  duo1448.dll, duo<ID>.dll, writer, reader and ID. The last three
  arguments are 4 4 1452, 3 3 1451, 4 4 1456 and 4 4 1460 respectively.
* 1457 and 1462 use wide-real.cpp with next659.dll and two duo DLLs
  (1452/1456 or 1456/1460), followed by individual paths in manifest
  order. Verify the file hashes before replay.
* 1458 and 1463 use wide-time.cpp with Baseline, next659.dll and
  two duo DLLs (1452/1458 or 1460/1463). From the research directory,
  run `py -B interleave-check.py results/<ID>.csv` on each CSV with
  the preceding results and manifests alongside.

Keep 1460 for research. The remaining cost of scanning and the
header regressions preclude promotion. Next, test whether reusing
the parser's literal reads can avoid a serial pass. Separately measure
the contribution of fixed 160-byte length tables before trying to
compress or suppress them. Keep file panels out of selection.
