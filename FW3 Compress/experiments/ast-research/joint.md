# Coding a predicted distance with the literal gap

1863–1875, Windows x64 i7-12700H, in-memory, 4 MiB externally
delimited frames. Four 610,000,000-byte development classes. All
output sizes include frame maps, tables, raw payload, dictionaries
and checksums. Archive indexes and file I/O are outside this test.
Retain [1860](pin.md) unchanged as the size control. Experimental
tags 254 and 255 are confined to this lab. No production, installer,
Silesia, competitor or desktop changes.

## Costs that survived block selection

[1863](results/1863.csv) and [1864](results/1864.csv) inventory
1860 with the original 1776 and 1777 executables. Each driver
restores all 584 frames and compares every source byte. Validate the
two views against the [previous representation](route.md) whose
packets were preserved by 1835. Medium changes relative to 1835:

|Emitted field|Delta bytes|
|---|---:|
|Wide coded literals including tables|−360,178|
|Wide stored literal sections|+62,840|
|Wide dictionary|+9|
|Standard literal sections|−1,884|
|Command sections|+41,953|
|Total|−257,260|

[1865](results/1865.csv) and [1866](results/1866.csv) read the
1835 and 1860 commands with Windows in fold-read.cpp. Reconstruct
actual distances from ranks and regenerate every section with
Weave. Require byte equality before replaying the state transitions.
[joint-bill.hpp](joint-bill.hpp) charges actual headers, bypass
widths, ANS transitions, final state bytes, stop and padding.
The command count increases by 60,616 on medium. The [earlier
counter](pin.md) saw 60,636 additional commands before final block
selection. Use the emitted ledger for bit costs.

|Medium component|Header delta bits|ANS delta bits|Bypass delta bits|Delta bytes|
|---|---:|---:|---:|---:|
|Gap|−2,600|−182,777|−29,942|−26,914.875|
|Match length|−823|+5,165|+3,186|+941.000|
|Distance|+15,536|+358,343|+169,565|+67,930.500|
|Fixed and padding| | | |−3.625|

The distance increase alone exceeds the net increase. In the new
[rank counts](results/1866.counts) 199,020 of 199,071 zero-gap
four-byte copies use rank 2. For gap 1 and copy length 5, 486,582
of 486,700 use rank 1. These are empirical regularities with
exceptions. Keep every other rank representable.

## A compound symbol

In [joint.hpp](joint.hpp) the 33 original gap symbols are retained.
For an exact gap of 0 through 11, use symbol 33 + gap **only** if
the distance has rank 2 at gap 0 or rank 1 at a positive gap.
The distance state then passes through unchanged, with no transition
bits and no extra bits. A distinct length model represents these
predicted matches. Preserve both ordinary length models and all four
distance models. The new gap table and extra length table are paid
for in every nonempty section. There is no per-file mode choice.

[1867](results/1867.csv) writes and reads 16 alternate streams for
each of 11,467 original sections with 48,121,868 commands. Rebuild
the control byte for byte. Verify each recovered gap, match length
and rank, both lanes' terminal states and bit exhaustion. This
section experiment keeps the original block decisions. Each mode
is a fixed codec with no per-section selector. The extended ranges
use the first N gap *symbols* and retain ordinary length residuals.

|Mode|Predicted symbols|Match length models|Easy delta B|Medium delta B|Total delta B|
|---|---:|---|---:|---:|---:|
|0|0|Original|0|0|0|
|1|0|Gaps 1–2 vs others|10,430|−64,578|−54,148|
|2|0|0, 1, 2, other|67,072|−327,052|−259,980|
|3|0|0, 1–2, other|30,768|−148,838|−118,070|
|4|3|Predicted vs other|−43,694|−122,245|−165,939|
|5|5|Predicted vs other|−41,638|−223,143|−264,781|
|6|12|Predicted vs other|−29,157|−345,968|−375,125|
|7|20|Predicted vs other|−25,087|−339,187|−364,274|
|8|3|Predicted, normal zero, normal positive|−41,945|−241,038|−282,983|
|9|5|Same three models|−35,770|−329,169|−364,939|
|10|12|Same three models|−17,587|−438,424|−456,011|
|11|20|Same three models|−9,167|−420,705|−429,872|
|12|3|Original|31,804|57,268|89,072|
|13|5|Original|41,576|29,067|70,643|
|14|12|Original|64,366|−20,052|44,314|
|15|20|Original|75,688|26,601|102,289|

Mode 10 wins on total size. On even and odd medium frames it saves
216,555 and 221,869 bytes respectively. Both halves were inspected.
The most useful comparison is with mode 14. Folding the predicted
rank into the gap without a new length context costs 44,314 bytes.
Adding that context saves another 500,325 bytes with the same
prediction rule. Omitting distance bits alone is insufficient.

## Full frames and timing

[1868](results/1868.csv) implements mode 10 on both tape and
sequence input. It uses a fifth identity transition row on write.
The two identity rows on read recover the predicted rank from the
gap without an extra state dependency. The gap lookup supplies both
table indices. [1870](results/1870.csv) retains the selected table
indices in the unused bits of the match and distance fields in
each tape token. It avoids repeating the class decision on the
backward pass. Both DLLs produce identical bytes. The size delta
matches the screen on every frame.

|Class|1860 B|1868 and 1870 B|Smaller / larger frames|
|---|---:|---:|---:|
|Easy|50,932,333|50,914,746|104 / 42|
|Medium|229,791,438|229,353,014|146 / 0|
|Hard|594,851,986|594,851,986|0 / 0|
|Random|610,001,898|610,001,898|0 / 0|
|Total|1,485,577,655|1,485,121,644|250 / 42|

[1869](results/1869.csv) and [1871](results/1871.csv) compare each
DLL with 1860 in a separate process. Use one warmup then alternate
the order for four single-worker rounds on CPU 0 or six 20-worker
rounds with automatic placement and FIFO. All 7,008 restores per
process match the original bytes. Timings are medians in ms. Changes
are medians of paired percentages. Compare each arm with its own
control. Positive means slower.

|Trial|Class|Workers|1860 encode / decode|Trial encode / decode|Encode change|Decode change|
|---|---|---:|---:|---:|---:|---:|
|1868|Easy|1|565.667 / 216.465|614.656 / 220.408|+6.95%|+2.20%|
|1868|Easy|20|62.921 / 36.111|65.741 / 36.046|+3.45%|+0.01%|
|1868|Medium|1|1496.688 / 545.429|1628.152 / 552.204|+9.74%|+1.24%|
|1868|Medium|20|173.793 / 66.913|183.652 / 66.925|+4.73%|+0.47%|
|1870|Easy|1|578.845 / 216.514|610.764 / 223.210|+5.22%|+3.09%|
|1870|Easy|20|65.176 / 35.835|69.176 / 35.951|+7.41%|+0.40%|
|1870|Medium|1|1474.813 / 550.463|1561.206 / 562.157|+6.31%|+1.72%|
|1870|Medium|20|181.999 / 65.292|184.108 / 66.168|+1.06%|+1.34%|

The new writer loses all four single-worker encode pairs in both
classes, in both tests. Moving table selection into the initial pass
does not compensate for the extra work. The single-worker medium
cycle penalty is 8.41% in 1869 and 6.28% in 1871. Attribution to a
specific instruction would require an additional experiment.

## Previously unseen files

[1872](results/1872.csv) checks [160 files](results/hold1872.csv)
selected after fixing both builds. Exclude SHA-256 matches against
54 previous numbered hold manifests. Verify hashes before and after
testing. Distinct files may still share content. On CPU 0 use one
warmup and six alternating rounds with rotated destination offsets.
Require every trial packet to match its own reference and every
1870 packet to match 1868. Compare all 2,240 restores to input.
Times sum per-file medians. Each group contains 32 files.

|Type|Raw B|Delta B|Smaller / larger|1860 encode / decode ms|1870 encode / decode ms|
|---|---:|---:|---:|---:|---:|
|DLL|73,032,856|−49,601|32 / 0|163.253 / 61.200|170.786 / 62.753|
|LIB|11,740,362|−2,528|27 / 5|16.862 / 6.022|17.875 / 6.211|
|H|3,861,837|−61|9 / 22|4.281 / 1.209|4.523 / 1.250|
|XML|2,611,580|−92|20 / 10|3.546 / 0.898|3.679 / 0.920|
|HTML|2,427,361|−257|26 / 4|6.208 / 1.614|6.496 / 1.652|
|All|93,673,996|−52,539|114 / 41|194.150 / 70.943|203.359 / 72.786|

Output falls from 28,609,181 to 28,556,642 bytes. DLLs account for
78% of input and 94% of savings. The panel shows a 4.74% encode and
2.60% decode time increase. Treat it as spent for future selection.

## Resource and safety checks

* 1868 rejects 1,448 invalid packets and 584 attempts to read a
  private packet with the other format's decoder. 1870 rejects
  1,156 malformed packets. Both versions cross-read each other.
* [1873](results/1873.csv) runs 714 guard-page cases across six
  patterns, seventeen input lengths and seven output capacities.
  There are 71 capacity refusals and 453 private packets.
* [1874](results/1874.csv) runs one process per DLL and worker count
  on medium. The peak working sets including the 610 MB input and
  harness buffers for 1860 / 1868 / 1870 were 604.383 / 604.430 /
  604.441 MiB with one worker and 882.250 / 881.418 / 881.867 MiB
  with twenty. There is no meaningful peak memory advantage.
* [1875](results/1875.csv) writes all 45 gap symbols through the
  tape and the plain command source. Compare packet bytes, read
  with Pulse and verify every length and rank including non-predicted
  combinations. 1,813 synthetic sections, 577,752 triples, 7,249
  rejections of malformed counts, short prefixes and zero terminators.
  These test the command codec in isolation. Some triples intentionally
  exceed what can co-occur in one block. No untrusted-input claim.

## Decision and reproduction

Keep 1860 for subsequent speed comparisons. Archive 1868 and 1870
as format experiments. No release promotion. The length distribution
is useful, but the extra work at every match is too costly. The next
test should leave the match loop intact and evaluate whether a cheap
context derived from an already available symbol can approximate the
length savings without adding a per-match prediction decision.
Use a new panel for independent confirmation.

Use the numbered snapshots under AST Bench/research1075 with the
[previous toolchain](pin.md). Keep a separate build directory and
codecs.h per DLL. Use br1868.cmd and br1870.cmd, then rename copies
of the resulting duo.dll in scratch to duo<ID>.dll. Compile drivers
with their matching lab<ID>.cmd files. Redirect stdout to results
as <ID>.csv unless specified below. Baseline is the fixed panel root.

* 1863 and 1864 reuse rank1776.exe and rank1777.exe with Baseline
  and duo1860.dll. 1865 and 1866 use rank1865.exe with Baseline
  and DLLs 1835 and 1860 respectively. Save stderr to <ID>.counts.
  Its fields are class, gap capped at five, length capped at eight,
  counts for ranks 1, 2, 3 and all explicit ranks.
* 1867 uses rank1867.exe with Baseline and DLL 1860. 1868 and 1870
  use rank<ID>.exe with Baseline and DLLs 1860 / 1868 and 1868 / 1870
  respectively.
* 1869 and 1871 use batch<ID>.exe with Baseline, 1860 and the
  preceding DLL. Convert <ID>.raw using joint-batch.py
  results/<ID>.csv <ID>.raw.
* 1872 uses rank1872.exe with 1860, 1870, 1868 and the files listed
  in hold1872.csv in order. joint-hold.ps1 was the initial selection
  tool. Use the saved hashes for replay. 1873 runs rank1837.exe with
  1868 and 1870.
* 1874 runs mem1838.exe with Baseline, DLL, numeric ID and workers.
  Use the 1838 CSV header, then append results for 1860, 1868, 1870
  in that order at one then twenty workers. Run rank1875.exe without
  arguments. Run joint-check.ps1 to verify DLL and result hashes,
  recompute bit ledgers, check all test rows and print the comparisons.
