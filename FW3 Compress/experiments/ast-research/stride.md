# Exact 1732 packets with a cheaper writer

1741–1762. Local Core i7-12700H and Clang targeting Alder Lake.
Follow the [phrase protocol](phrase.md). Four 610,000,000 B RAM
classes, 4 MiB frames and all emitted bytes including maps, headers,
digest and dictionaries. The harness supplies boundaries. No
production, archive scheduler, remote, Silesia or competitor changes.
Keep 1709, the 1732 writer and the new DLLs in separate snapshots.

## Costs and selected algorithms

[stride.cpp](stride.cpp) compresses and restores easy and medium
with 1732, then extracts every accepted phrase section. Rebuild the
dictionary and the entire coded section including length tables and
lane terminators. Require byte equality against the original 1732
data and compare the decoded literals. All 286 dictionaries and
8,730 sections checked per pass per method. One warmup, three passes
on CPU 0. Rotate the variant order per frame. Numbers below are
medians of sums by pass. Time stamp counter ticks are distinct from
thread cycles. Instrumentation includes timer overhead.

[1741](results/1741.csv) locates the costs. Medium training is
25.659 ms and literal encoding 210.220 ms. Scanning and counting
take 323.403 million ticks, tree building 75.102 and bit packing
156.408. Easy gives 22.782 / 20.223 / 12.776 million ticks.
Separate engine calls are needed to judge total speed.

* [1742](results/1742.csv) tests the original scan, AVX2 gather,
  two independent half lookups and masking the pair bits. Repeat
  with four frequency banks. Gather increases medium scan ticks from
  308.912 to 401.382 million. Masking with four banks takes 305.439.
  Preserve the simpler scanner.
* [1743](results/1743.csv) compares parent materialization, one
  branch per queue pop, two sentinel pops, parallel two-child choice,
  paired branches and runs. On medium these take 75.152 / 46.669 /
  41.401 / 46.919 / 42.485 / 42.737 million ticks for the tree.
  Choose sentinel mode 2. Tree time falls 44.9% on medium, 32.2% on
  easy. Comparing across runs would conceal shifts in CPU load.
* [1744](results/1744.csv) left-aligns the code and puts its length
  in the low bits of the same word. Combine four or five entries.
  Medium bit packing takes 157.196 million ticks for the original,
  then 171.616 / 157.842 / 156.608. Retain the original layout.
* [1745](results/1745.csv) counts only window starts and pairs.
  Derive the other byte frequencies by summing the corresponding
  rows of the pair histogram. Also cache prices for single bytes
  and counts under 256. Original, row sums, cached prices and both
  take 25.343 / 23.533 / 24.416 / 22.622 ms to train on medium.
  Use both. Never count an edge between different windows.

### Why the shorter tree calculation works

Number internal nodes in ascending construction order. Parent i
consumes two children. At the beginning of a depth, the first
parent's saved internal queue cursor gives the first internal node
of the next depth. The difference is the number of internal
children. Subtract that from twice the current parent count to get
the leaves. Once the leaf queue is empty the cursor is exactly
2*i minus the alphabet population. No more weights are needed.
[stride-tree.hpp](stride-tree.hpp) retains the original leaf-first
tie break. Clipping and canonical assignment remain unchanged.

## Safety and equivalence

In 1732, the declared three-byte expansion object occupied more
space than the offset of the command workspace. Valid expanded
payloads fit below that offset. No incorrect restoration was observed.
Avoid reusing any part of a live object. [1746](results/1746.csv)
checks the write cursor before each unrolled group and each tail
symbol. Even the largest group consumes at most 20 symbols, writes
at most 60 decoded bytes and one extra byte in the last word store.
Reserve the 128 KiB limit plus 64 bytes and use that same constant
for the start of the aligned command workspace.

[1748](results/1748.csv) compares all codewords with the previous
builder on 51,360 histograms including empty, singleton, tied,
skewed and random populations. Check 19,683 overlap patterns, 512
guarded streams, 1,536 required failures and 224 expansion errors.
The latter include changing all pairs to triples on a full block
with an inaccessible page immediately beyond the allocation.

[1746](results/1746.csv) and [1758](results/1758.csv) each reproduce
all 584 packets of 1732, cross-decode with the original and reject
1,156 corruptions or short inputs per candidate. Total 1,485,834,915 B
including unchanged hard and random frames. This preserves the
307,345 B saving vs 1709. [1759](results/1759.csv) compares all
three writers at 714 guarded frame capacities, including 453 private
packets and 71 cases returning zero.

## End-to-end comparisons

[1747](results/1747.csv) rotates 1709, 1732 and 1746. One warmup,
then three single and six parallel runs per input. All 9,636 restores
including warmups checked, with cross-reads in addition. The timing
columns are medians in ms. Changes are medians of paired percentages.

|Set|Workers|Op|1709|1732|1746|1746 vs 1732|Wins|
|---|---:|---|---:|---:|---:|---:|---:|
|Easy|1|Pack|595.269|606.212|604.173|+1.18%|1/3|
|Easy|1|Read|217.672|216.065|217.335|+0.62%|1/3|
|Easy|20|Pack|65.893|67.677|67.605|−0.41%|4/6|
|Easy|20|Read|36.808|36.645|36.591|−0.10%|3/6|
|Medium|1|Pack|1495.254|1505.395|1507.417|+0.32%|1/3|
|Medium|1|Read|548.625|534.287|530.279|−0.42%|2/3|
|Medium|20|Pack|183.744|185.083|185.680|−0.58%|4/6|
|Medium|20|Read|66.653|66.368|68.308|+2.12%|1/6|

[1749](results/1749.csv) pairs execution per frame on CPU 0, rotating
all six orders after warmup, 6,132 pack and restore pairs. Vary
the output offset by cache lines and check every emitted byte.
Compare 1746 to each predecessor on the same pass. Median changes
in percent below. The last two columns are thread cycle changes.

|Set|Op|Wall vs 1709|Wall vs 1732|Cycles vs 1709|Cycles vs 1732|
|---|---|---:|---:|---:|---:|
|Easy|Pack|+0.41|−0.42|−0.11|−0.28|
|Easy|Read|−1.62|0.00|−0.83|+0.07|
|Medium|Pack|+0.44|−0.59|+0.30|−0.99|
|Medium|Read|−1.92|−0.29|−1.37|−0.22|

Medium encode cycles and time decrease in all six comparisons
against 1732. The three batch rounds above do not show that effect
reliably. The gap to 1709 in medium encode cycles moves from
+1.33% for 1732 to +0.30% for 1746.

Five previously used file panels. Check hashes before and after,
one warmup and six rotated passes. Sum median per-frame times in
ms, pack / read. The original 1751 validator omitted the argv offset
of four when checking order. Fix the check and validate the original
rows without repeating the measurements.

|Run / manifest|Frames|1709|1732|1746|
|---|---:|---:|---:|---:|
|[1751](results/1751.csv) / 1524|61|204.648 / 70.491|207.064 / 69.362|204.487 / 69.242|
|[1752](results/1752.csv) / 1700|55|231.895 / 84.447|234.827 / 83.291|231.560 / 82.910|
|[1753](results/1753.csv) / 1607|51|34.251 / 11.147|34.593 / 11.086|34.499 / 11.026|
|[1754](results/1754.csv) / 1717|44|88.463 / 31.297|90.064 / 30.971|88.470 / 30.650|
|[1755](results/1755.csv) / 1740|46|160.931 / 55.527|164.019 / 54.829|161.162 / 54.612|

## Compact writer

[1756](results/1756.csv) estimates the total bit count by summing
frequency times code width. The sum of four lane byte counts is
between floor(bits/8)+1 and floor(bits/8)+4 including stop bits.
Store raw immediately when the lower bound cannot win. Write directly
only when the upper bound plus seven bytes of store slack fits within
both the destination and the original reserved section. Otherwise
buffer the four streams. Counting and parsing finish before any
overlapping write. The bit timer now includes length table packing
for both arms. Medium section time drops from 192.361 to 190.628 ms
while easy grows from 17.580 to 18.055. [1757](results/1757.csv)
adds 2,048 overlap tests and one-byte-short output checks to 1748.

1758 combines direct writes with a freshly cleared 128 KiB lookup
in existing command scratch after the last command write. This removes
the separate thread-local table. Compare process peaks including
input and output buffers on the medium set in MiB.

|Run|Workers|1709|1732|1746|1758|
|---|---:|---:|---:|---:|---:|
|[1750](results/1750.csv)|1|604.148|604.770|604.785|–|
|1750|20|881.688|883.578|883.082|–|
|[1760](results/1760.csv)|1|604.160|–|604.785|604.414|
|1760|20|881.492|–|883.027|882.266|

[1761](results/1761.csv) follows 1747 with 1709, 1746 and 1758.
Time columns are medians in ms. Every packet with the private
format must match across 1746 and 1758 and cross-decode.

|Set|Workers|Op|1709|1746|1758|1758 vs 1746|Wins|
|---|---:|---|---:|---:|---:|---:|---:|
|Easy|1|Pack|586.056|584.711|589.198|+0.21%|0/3|
|Easy|1|Read|215.544|212.309|214.312|+1.48%|0/3|
|Easy|20|Pack|65.455|66.528|66.163|+0.15%|2/6|
|Easy|20|Read|36.991|37.072|36.952|+0.25%|3/6|
|Medium|1|Pack|1483.141|1489.557|1505.234|+1.15%|1/3|
|Medium|1|Read|544.184|539.921|540.227|+0.25%|1/3|
|Medium|20|Pack|180.903|184.853|183.307|−0.75%|5/6|
|Medium|20|Read|67.410|66.197|67.404|+2.38%|2/6|

[1762](results/1762.csv) repeats the 1749 protocol with 1709, 1746
and 1758. Median paired changes in percent follow.

|Set|Op|1758 wall vs 1709|Wall vs 1746|Cycles vs 1709|Cycles vs 1746|
|---|---|---:|---:|---:|---:|
|Easy|Pack|+0.26|+0.21|−0.28|+0.09|
|Easy|Read|−1.37|−0.60|−0.87|+0.03|
|Medium|Pack|+0.09|−0.50|+0.02|−0.11|
|Medium|Read|−2.12|+0.04|−1.55|+0.08|

Medium pack cycles decline vs 1746 on all six passes, but by only
0.11% at the median. The wall time sign differs from 1761. Across
the two experiments, 1758 is close to the original 1709 single
encode cost on a per-frame basis. It retains the smaller format,
but the 20-worker medium pack time is 1.52% higher than 1709 in
1761. Do not claim an overall win. Preserve 1709 as the baseline,
1746 as the reference for the five file panels and 1758 as the
lower-memory phrase candidate. Keep the bounded expansion fix for
all subsequent phrase engines. The direct writer and scratch reuse
are combined in 1758. Their separate full-frame effects are unknown.

Next investigate the time spent in the match search and command
writer in the integrated engine. Measure per-frame CPU time and
worker completion times separately. A 45% tree-building improvement
alone has limited leverage on the full compression cost.

## Reproduction

Use [run.md](run.md) with the per-ID snapshots under AST Bench/research1075.
Build br1746.cmd with WIDE_STRIDE and br1758.cmd with WIDE_COMPACT
in addition. Preserve both original snapshot revisions. SHA-256 follows.

* 1746 3C778AD1C16ADF2EE68C318E5342E99272EF9830FEAD616CE0E43D7E08412C0C
* 1758 DDA6F8FF70102BBE13E5CE35EE6B492B841B909F09CF8AC6F4FCDC01E31B2C4B

Run lab<ID>.cmd then rank<ID>.exe unless specified otherwise. Save
stdout as results/<ID>.csv. Run validators with that filename.

* 1741–1745 and 1756 take Baseline and 1732. 1746 and 1758 add
  their own DLL as the last argument. 1748 and 1757 take no arguments.
  1759 takes DLLs 1732, 1746, 1758. Validate with stride-check.py.
* 1747, 1749 and 1750 use 1709, 1732, 1746. 1761, 1762 and 1760
  use 1709, 1746, 1758. For 1747 and 1761 run batch<ID>.exe with
  Baseline then the three DLLs. Supply the raw output path as a
  second argument to stride-batch.py. For 1749 and 1762 use the
  same argument order and ticket-check.py. Mode 3 in the report
  compares the last DLL with the second. For 1750 and 1760 use
  mem<ID>.exe with Baseline, DLL, ID and worker count, first one
  then twenty workers. Append to the 1491 header. Use stride-check.py.
* 1751–1755 use hold<ID>.exe with 1709, 1732, 1746 and the files
  from the corresponding manifest in order. Use stride-panel.py.
  Validate SHA-256 before and after the run.
