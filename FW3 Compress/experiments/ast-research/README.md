# AST independent experiments 1075–2023

[Isolating sparse copies](kernel-compare.md) covers 2021–2023.
1989 retains the hard restore benefit. Isolating the operator gives
mixed results. Keep both previous builds and make no promotion.

[Streaming sparse restores and the desktop gate](gap-move.md) covers
1986–2020. With unchanged bytes, fixed 1989 policy 18 reduces hard
restore time 18.34% and 23.22% at one and twenty workers. Medium
single encode time rises 2.96%. The 265K Silesia result is 67,183,701
bytes with 609.88 / 2,012.29 MB/s at one and 7,457.37 / 20,808.95
at twenty. No gate passed. Retain 1981 and 1989. Use 2012–2018 for
the corrected fixed-build comparisons.

[Clustered sparse search](island-cluster.md) covers 1976–1985.
Policy 18 saves 1,918,177 bytes and cuts hard single-worker encode
time by 9.57% with +0.52% restore time. Policy 13 saves 2,505,736
bytes with −4.86% encode and +1.04% restore. Neither establishes
a parallel speedup. Both remain experimental. No Silesia rerun.

[Forward literal planning](plan-forward.md) covers 1964–1975. Scalar
forward selection cuts isolated medium planner ticks by 7.88% but
does not improve whole-codec encode time. Keep the reverse path.

[Complete mixed frames](literal-frame.md) covers 1951–1963. Mode 5
saves 101,371 bytes vs 1929 across four development classes. On 67
new files it saves 7,038 bytes and 3.39% in restore time. Single-worker
medium encode rises 1.78% in the shared DLL. No parallel restore win.
Keep both modes 4 and 5 for research and preserve 1929.

[Mixed literal sections](literal-plan.md) covers 1946–1950. On medium,
limiting the search to weak compression cuts section restore time 5.43%
and saves 5,903 bytes with +0.02% encode time. On 80 eligible new files
the changes are −3.17%, −1,214 bytes and +2.22%. The experimental syntax
has only been tested at section level. Keep the 1929 control.

[Literal reconstruction](literal-replay.md) covers 1937–1945. Literal
expansion occupies 178.4 of 595.0 ms on medium. Joining output stores
improves the isolated section reader by 3.95% but shows no consistent
whole-codec gain.

[Separately linked readers](isolate.md) covers 1928–1936. With
unchanged packets, 1929 cuts single-worker restore time by 1.57–1.94%
on precompressed data, 2.09–2.77% after encoding and 2.92% across 96
new files. Twenty-worker restore differs by less than 0.4% either
way in the two batch tests. Retain 1911 as control and 1929 for
single-worker research. No new Silesia result or release change.

[Command reading and copy costs](restore.md) covers 1916–1927.
Packing widths and looking up transition rates cuts isolated read
time by 8.22% on easy and 10.05% on medium. In the shared DLL the
easy single-worker restore is 7.67% faster. The fixed 1920 build
does not sustain the gain. Keep 1911 as the control.

[Shared decoder and vector comparison widths](mix.md) covers
1906–1915. 1911 preserves all 1860 packets. Easy encode time falls
10.17% on one worker and 6.16% on twenty. Easy single-worker restore
rises 5.45%. On 96 fresh files encode falls 3.42% and restore rises
0.33%. The four-class development total is 1,682,860 bytes smaller
than the archived Zstd 4 run. The Silesia gate remains open.

[Bounded vector match extension](match-end.md) covers 1890–1905.
1894 saves 4.08% and 3.99% in single-worker encode on two fresh
panels but costs 5.45% on parallel medium. Restricting vector
extension to the existing text policy in 1900 saves 8.69% and
4.88% on easy with one and twenty workers. Medium parallel encode
moves +0.23%. All 584 packets remain identical to 1860. Preserve
both trials and the control.

[FW3 coverage and adaptive length models](channel.md) covers 1876–1889.
On 1860, FW3 paths handle 50.13% of input and 99.28% excluding
direct bytes. Adaptive length tables save 370,521 bytes across the
four classes. 1881 saves 36,833 bytes on 149 new files but takes
0.81% longer to encode and 3.12% longer to restore. Keep 1860 as
the speed control.

[Predicted distances and length contexts](joint.md) covers 1863–1875.
Combining short gaps with predicted ranks saves 456,011 bytes on the
four development classes when the length model also changes. The new
format saves 52,539 bytes across 160 fresh files but raises encode time
4.74% and restore time 2.60%. Preserve both experimental codecs and
retain 1860 for speed comparisons.

[Core selection and stream-relative probing](pin.md) covers 1853–1862.
Pinned identical controls and a single binary fail to confirm the
earlier worker selection gain. Keep the general loop. On medium the
fixed 1860 build saves 257,260 bytes against 1835 with +0.071% encode
time. On 265 files it saves 102,577 bytes for +0.20% encode time.
It preserves the decoder syntax. Keep as a research candidate.

[Failed probes, text search and worker selection](miss.md) covers
1832–1852. The 1835 text loop preserves 1818 packets and reduces
encode time by 2.84% across 85 new text inputs. On medium, selecting
1835 on P cores and 1836 on E cores cuts paired worker cycles 1.56%.
Parallel wall time needs a pinned control. Adapting the first search
step in 1849 saves 106,483 bytes across 265 files for 0.13% more
encode time. Keep 1818 as control and all changes experimental.

[First and continuing probes](scout.md) covers 1815–1831.
Splitting the first match attempt into a separate path in 1818
preserves 1765 packets. Medium encode cycles drop 2.27% on CPU 0
and 2.33% on CPU 12. Across 270 files encode time drops 2.19%
and restore time rises 0.44%. Parallel changes fall within the
spread between identical copies of the control. Keep 1818 for
research and retain 1765 as the control.

[Command emission and short sections](relay.md) covers 1801–1814.
Deferred histograms and paired length tables lose their isolated
gains inside Slot. Merging distance codes saves 0.59% on medium
and costs 1.98% on easy in the six-order comparison. Across 270
separate files a simple coding path shrinks all 40 short sections
but saves only 1,540 bytes. Keep [1765](route.md) unchanged.

[Bounded restore scheduling](balance.md) covers 1792–1800.
Walking descriptors predicts cycles more accurately but slows the queue.
Inspect only the last two waves and reorder when the predicted costs
vary. The bounded implementation cuts paired aggregate restore time
3.72% on 24 mixed layouts and 1.91% across three orders of a 300 MiB
file sample vs FIFO. Keep 1765 and FIFO as controls. No change to
the archive format, production or Silesia.

[Restore dispatch and the private block reader](finish.md) covers
1780–1791. 1781 and 1782 read private frames directly but increase
easy decode cycles. Keep 1765 as the speed control. On 24 layout
tests, automatic ordering cuts paired aggregate restore time by
0.95%, full weighting by 3.42%. Larger permutations expose losses.
No production or Silesia changes.

[Local match state and private codec coverage](route.md) covers
1763–1779. In 1765, FW3 reconstructs 50.14% of the input and
99.28% of non-direct bytes. Local state cuts single-worker encode
cycles by 2.60% on easy and 1.86% on medium vs 1758 at identical
output. Flat table addressing loses. Keep 1765 for research with
1709 and 1758 as controls. No production or Silesia changes.

[Faster Huffman construction and shared workspace](stride.md) covers
1741–1762. 1746 and 1758 reproduce 1732 exactly and bound the
expanded literal buffer separately from live command storage.
1758 brings the medium single encode gap to 1709 down to 0.09%
in the per-frame comparison, with a 2.12% reduction in decode time.
Parallel medium encode still costs 1.52% more in the batch test.
Keep all three controls. No production or Silesia changes.

[Private codec coverage and literal phrases](phrase.md) covers
1725–1740. In 1709, FW3 paths reconstruct 50.12% of all input and
99.28% after excluding direct storage. 1732 extends selected pairs
to triples. It saves 307,345 bytes vs 1709 and shrinks five file
panels in aggregate. Medium decode improves but encode slows in
all ten paired trials. Keep 1709 and isolate research tags 238/239.

[Adjacent frequency coding and block attribution](duel.md) covers
1705–1724. Predict the storage width of each normalized count from
the next higher symbol and infer symbol zero from the total. 1709
saves 242,334 more bytes over 1694 and shrinks all 211 validation
frames. It uses no trained table. Keep tags 236/237 isolated.
See the full timing and validation results before choosing a writer.
No production, desktop, Silesia or competitor changes.

[Independent length alphabets](tier.md) covers 1691 and 1693–1704.
1694 saves 103,527 bytes vs 1682 on the RAM set. A fresh 48-file
panel saves 17,554 bytes, but mixed files grow 2,074 bytes and
batch encode times increase. Keep the new 234/235 tags separate.

[Fused token costs](ticket.md) covers 1680–1690 and 1692. The
isolated writer saved 19–29% of its time. The full-engine effect is
much smaller. 1682 preserves the 1670 stream. Retain both controls.
No changes to production, the desktop or Silesia.

[Short distance ranks and coverage](fold.md) covers 1665–1679.
1670 saves 175,662 bytes over 1635. Medium single encode time
falls 2.73% but parallel encode is mixed. Private paths reconstruct
50.12% of the 2.44 GB RAM input and 99.28% excluding verbatim
bytes. Keep the new tags 232/233 isolated. Production, desktop
and Silesia baselines are unchanged.

[Direct Slot commands and literal placement](link.md) covers
1643–1664. The final audited path skips all 48,061,462 private
SeqDef writes and 199,105,420 bytes of literal copying. 1655
reduces encode time by 1.12–3.11% vs 1635 in the RAM batches.
1656 wins three file-panel encodes. Both lose single-worker
decode time. Keep 1635, 1655 and 1656 separate. No format,
production or Silesia change.

[Two-ended reads and an absolute bit cursor](cursor.md) covers
1622–1642. 1635 matches 1614 bytes. Medium paired encode time falls
2.10% single and 4.92% parallel. Single decode improves 2.00% on
medium and 3.19% on easy. Parallel decode costs 0.84–0.95% more.
File panels are mixed. Keep 1635 as a candidate, preserve 1614.
No changes to production or Silesia baselines.

[SIMD distance history and coding coverage](range.md) covers
1609–1621. 1614 keeps the 1596 bytes and cuts medium decode time
by 12.84% single and 6.30% parallel. Easy parallel costs 0.97%
more. Private coding accounts for 98.88% of coded output or 18.52%
including direct bytes and framing. Production and Silesia unchanged.

[Combined search and command coding](join.md) covers 1587–1608.
Preserving distances from the search removes a redundant history
calculation. 1596 matches all 1543 packets and wins 18/18 paired
encodes, cutting time by 3.12–4.80%. 1602 additionally saves 834,651
bytes on easy and 39,390 on 50 fresh development files. It grows the
binary panel by 7,037 bytes and gives up some speed vs 1596. Keep
1596 as the private speed control. No production or Silesia change.

[Nearby match distances and independent coverage](echo.md) covers
1570–1586. Separate prediction symbols save 570,139 bytes across
2.44 GB. A prefix selector keeps 324,135 bytes of that gain. Both
increase encode and decode times on the single-worker tests. Keep
1543. Search coverage and the share of private output measure
separate stages and cannot be added together.

[ANS table construction and implicit peak counts](pulse.md) covers
1549–1569. Prefix masks speed up table construction. Whole-frame
timings remain mixed. The separate 1562 format saves 70,995 bytes
over 2.44 GB and 4,783 bytes on 48 new files. All 876 targeted
model mutations are rejected by the frame decoder. Preserve 1543
as the control and keep production unchanged.

[Restoring match commands in one pass](run.md) covers 1534–1548.
Discard 1536 after a guarded 15-byte literal input exposed an overread.
The corrected 1543 preserves 1528 packets. Single-worker decode
medians fall 16.6% on easy and 5.5% on medium. A new 60-file panel
shows 8.5% lower summed decode time. The private reader remains slower
than 1489 in the development comparison. Keep production unchanged.

[Search responsibility, coded bytes and writer costs](emit.md)
covers 1526–1533. The 1528 research writer emits the same packets as
1521. Private coding accounts for 98.88% of coded bytes and 18.52%
of all output. The 1064 production control uses independent reference
removal and search for 55.51% of non-Store input. Reverse emission
takes about 21% less time and twenty-worker peak working set falls
7.96 MiB vs 1521. End-to-end speed is mixed. Keep production unchanged.

[Interleaved command states and direct encoding](weave-cmd.md)
covers 1515–1525. The 1521 DLL writes its own command format
directly. All 584 packets match standalone regeneration. Savings
vs 1489 are 858,840 bytes across four sets and 141,838 bytes on
52 independent files. Medium encode and decode times rise at both
worker counts and peak working set grows by 16.75 MiB at twenty.
Keep this as research only.

[Conditional coding for match commands](cmd.md) covers 1502–1514.
The private table-based ANS stream saves 851,142 bytes vs 1489 over
the four classes. The first ordering saves 80,250 bytes on 62 more
files. Lookahead and separate execution improve decoding, but the
12-byte command variant still takes about 35% longer than 1489 on
easy and medium. The experiment transcodes existing frames. Keep
the original candidates, production and frozen Silesia results.

[Coded byte shares, parallel literal streams and rANS](quarter.md)
covers 1493–1501. In 1489, private sections, dictionaries and sparse
records account for 56.96% of coded bytes, 10.70% of all output.
The four development classes include 1,208,166,929 direct bytes.
Keep 218. The contiguous quarter streams give no convincing parallel
advantage. The log-11 rANS screen saves 154,000 bytes on medium
but grows easy by 213,554 and slows both directions. No change to
production, 659 or the desktop Silesia baseline.

[Training on committed literals and compacting in place](yield.md)
covers 1477–1492. 1483 saves 5,591,264 bytes vs 659 across 2.44 GB
and 1,533,704 vs 1475. Medium encode times fall 4.25% and 4.66%
vs 1475. The 72-file panel shrinks another 77,234 bytes vs 1475.
1489 preserves every tested byte while saving 28.45 MiB of peak
working set at 20 workers. Its medium decoder loses every paired
trial vs 1483. Preserve both candidates. Production, 659 and the
frozen Silesia results remain unchanged.

[Grouped scanning and adaptive length tables](wide-scan.md) covers
1464–1476. SIMD commit cuts paired medium encode times vs 1460 by
17.65% and 12.38% with identical output. The separate 217 format
and the 1475 policy save 4,057,560 bytes vs 659 across 2.44 GB.
Hard and random match 659 byte for byte. On 72 independent files
1475 saves 202,144 bytes but encoding and decoding still trail 659.
Do not promote. Keep 659, production and Silesia unchanged.

[Four-lane 320-symbol literal coder](wide.md) covers 1450–1463.
1460 saves 3,683,269 bytes vs 659 on medium. Decoding takes 15.06%
and 8.18% less time than 1448 but still trails 659. All 24 DLLs
shrink and all 24 headers grow across two new panels. Coded literal
sections account for 63.72% of the experimental output. Keep the
release, 659 and the frozen Silesia checks unchanged.

[Pair dictionary on post-parse literals](duo.md) covers 1445–1449.
Full training saves 5,696,180 bytes on medium in a transcoder.
The integrated sample-based engine saves 3,778,809 bytes on 610 MB,
improving all 146 frames but slowing both operations. Kernel 4 cuts
the new decoder's paired times 18.00% and 11.40%. On 24 independent
files it is still slower than 659. Keep this private. Next examine
combining pair expansion with Huffman decoding.

[Missed runs and synchronized seeds](lead-study.md) covers 1438–1444.
In offline replay, visiting corresponding source and destination
positions for run heads recovers 142,523 bytes vs 757. Without hints,
1440 saves 37,536 bytes on hard and has no reliable speed win over
757. Leave 659, 757, 1417 and production 1064 unchanged.

[Retained matches and local repetition](retained.md) covers 1430–1437.
Of the hard bytes copied only by 1417, 74.4% lack a target probe or
corresponding source insertion in 757. Fixed 1432 reproduces 757
exactly across the four development sets without a clear speed win.
Both lose 115,661 bytes vs 659 on 16 fresh files. Keep the existing
controls. Next measure how one missed match affects later probes.

[Sparse traversal costs](ridge.md) covers 1415–1429.
1417 reproduces 1414's bytes and wins 11/12 parallel hard encodes
against it. 1425 beats 659 there but loses to the existing sparse
757 control on size and speed. Keep 659, 757 and 1417 separate.
Next compare retained match distances and index reuse on hard frames.

[Finding repeated regions after long literal runs](islands.md) covers
1393–1414. Content-selected probes recover the hard archive loss.
In the separate 4 MiB harness 1414 saved 233,285 bytes vs 659 but
hard parallel encoding took 3.04% longer. Keep the archived 659 and
production 1064. Measure sparse traversal cost next.

[Search cost and archive attribution](short.md) covers 1372–1392.
FW3 reference removal and independent search cover 30.163% of
the development input in 1064 and 53.495% in Orbit 570. Excluding
AST Store gives 55.512% and 98.452%. The archive ledger localizes
the hard regression to one 6,509-byte loss offset by a 28-byte win.
The new search variants do not reliably beat 570. Preserve 1064 and 659.

[Match boundaries and relative distances](lead.md) covers 1347–1371.
Predicting match lengths did not help. Reusing validated distances
in 570 cut the traced compact search time from 323.104 to 304.498 ms
with the same commands and compressed payload as 164. It still trails
the 1064 control. Retain 570 for research and keep 1064 and 659 intact.

[Independent dual-index search](orbit.md) covers 1329–1346.
Mode 180 saved 87,425 bytes across four development archives. The
single-worker slowdown persisted in the timed confirmation. The
extra time was concentrated in the 15-bit matcher. Keep 1064 and
the research 659 control unchanged.

[Match coverage and literal coding](hprice-speed.md) covers 1320–1328.
On the four development archives, 1064 reference removal plus the
FW3 paired search covered 30.16% of original bytes. Including the
modified upstream parser gives 47.82%. The research literal change
saved 75,641 bytes but did not consistently improve throughput.
Keep the archived 659 adapter and the production engine unchanged.

[Codec boundaries and Huffman policy](hprice.md) covers 1316–1319.
The 1064 archive and 659 research adapter have different routing.
Measured 12,281 regular blocks through the custom matcher in the
research build. Reducing the literal gain threshold saved 65,126
bytes, while unconditional reuse of valid tables cost 10,995,151.
Keep 659 and the production build unchanged.

[Direct suffix streams](border.md) covers 1306–1315. Direct emission
saved 787,722 bytes on medium and 31,827 on nine independent files.
An unconditional suffix store cut median single-worker decode time
from 599.135 to 526.718 ms, still behind 659 at 496.035 ms. No change
to production, the 659 control, desktop or frozen Silesia measurements.

[Wire costs, sparse records and literal boundaries](budget.md) covers
1296–1305. Layout 4 saved 1,269,349 bytes on hard, but just 20,068 on
six independent packages and showed no consistent speed gain. A separate
transcoder grouping the last unmatched byte before each match saved
787,042 bytes across all 146 medium frames. No direct engine timings
yet for that transform. Preserve 659, production and frozen Silesia.

[Predicting explicit distances](offset.md) covers 1288–1295.
Map 97 saved 466,326 bytes on the four development inputs, including
the private map identifier. A separate control with the same unused
range grew by 26,748 bytes. Single-worker medium encode and decode
times increased 2.39% and 3.52%. Keep 659 and leave production,
the desktop and the frozen Silesia check untouched.

[Growing match history](reach.md) covers 1279–1287. Prior offsets
weakly predicted the value of a larger index. 816 preserved history
through two AVX2 expansions and saved 458,986 bytes on medium, but
lost 10/10 parallel encode pairs. No change to 659, production,
desktop, holdouts or the frozen Silesia measurements.

[Displaced matches and index density](reuse-policy.md) covers 1273–1278.
On 610 MB medium, 781 saves 2,261,634 bytes vs 659 and improves all
94 normalized frames. Encode time increases 2.52% on one worker and
5.61% on twenty. One-use credits, three-byte slots and larger steps
failed to recover the speed. Keep 659. No production, desktop,
holdout or Silesia change.

[Probe placement and sparse history](probe-policy.md) covers 1259–1272.
757 selects a 256 KiB active table from the running and preceding
literal fractions. Hard 610 MB encode time on 20 automatic workers
fell 8.92% and 6.85% in separate runs with 82,909 fewer bytes.
All 16 pairs improved. Other sets and the VSIX batch had no clear
speed gain. Retain 659 as the balanced reference and 757 for sparse
work. No production, desktop or Silesia change.

[Probe gaps and sparse blocks](gap-lab.md) covers 1247–1258.
687 shrank 92/94 normalized medium frames and 31/31 normalized
frames on separate DLLs but increased encode time. 715 saved
145,110 bytes on a separate JAR batch and cut single-worker encode
time 12.65% with a 3.55% decode penalty. Automatic parallel gains
were inconsistent. Preserve both experiments and keep 659 as the
balanced reference. No production, desktop or Silesia change.

[Encoder cost](encode-cost.md) covers 1239–1246. The normalized
path accounts for the one-worker loss. Screened 24 alternatives
for emitting bits, coding lengths and storing matches. The two
fixed builds 660 and 665 preserved all four sets byte for byte
but failed to improve full medium encoding consistently. Keep
659. No holdout use, production change or Silesia refresh.

[Short-copy decoding](decode-cost.md) covers 1229–1238. Candidate
659 preserves 654's packed bytes. Median one-worker medium decode
time fell 5.83% vs 654 and 3.62% vs 573 in a common process. Parallel
decode was essentially tied. One-worker encode still took 1.92%
longer than 573. Preserve all three. No production or Silesia change.

[Prefix matching and table footprint](prefix-lab.md) covers 1220–1228.
On normalized addresses 654 uses six-byte keys and 512 KiB of active
slots. At 20 workers the laptop reduced medium encode time 13.38%
and a separate DLL batch 14.19% with smaller packed output in both.
Single-worker decode regressed. Keep 573 as control, 654 for research,
and the prior production build and Silesia results unchanged.

[Physical cores and parallel dispatch](core-queue.md) covers 1213–1219.
With 573 unchanged, automatic dispatch cut local mixed encode time
12.02% and decode time 7.92% vs FIFO over 12 balanced trials. Across
four disjoint sets the median sum of encode times fell just 0.83%
with 6/12 wins. Keep this outside production. No Silesia rerun.

[Candidate checks and match boundaries](walk-lab.md) covers 1209–1212.
620 reproduced 573's packed bytes across 2.44 GB and eight independent
files. On the laptop, medium encode time fell 2.17% at one worker but
rose 1.45% at twenty. Keep 573 as control and 620 for research. No
production change or Silesia run.

[Conditional inverse costs and selection](inverse-cost.md) covers
1204–1208. Checking the last quarter of the first literal block
reduced local 20-worker medium decode time by 6.52% vs the prior
two-layer prototype. It still took 5.92% more time than 573. All
seven separate files round-tripped, with 135,915 bytes saved in
total and growth on one DLL. Retain 573. No Silesia rerun.

[Post-parse pairs and alternating transforms](pair-lab.md) covers
1199–1203. The single-pass two-layer candidate saved 1,812,015 bytes
on 2.44 GB and 0.91% on six separate files. It lost all six local
20-worker decode comparisons on medium. Keep 573 and 548. No
production change or Silesia rerun.

[Literal inverse costs and independent lookups](lane-lab.md) covers
1195–1198. Identity lookups reproduce most of the decode overhead.
AVX2 reduced pair decode time by 6.86% vs scalar, but both grew the
output by 282,948 bytes vs 573 on 35 development frames. Retain
the existing controls and frozen Silesia measurements.

[Repeat paths and conditional literal coding](literal-lab.md) covers
1190–1194. Reassigning legal distances saved just 136,018 bytes over
2.44 GB. A private previous-byte rank transform saved 10,755,058
bytes with full training and 5,871,535 with a single parse. On five
independent files the single-pass decoder took 92.48% more time than
573. Keep this outside production and preserve the Silesia baseline.

[Competing match starts](overlap.md) covers 1185–1189. The offline
survey found alternatives hidden by short matches. On 2.44 GB,
588 saved 1,330,588 bytes vs 573 but increased encode time by
4.01% on one worker and 2.22% on twenty. Independent binaries
confirmed the size and time tradeoff. Do not promote the change.
The frozen Silesia checks and production build are unchanged.

[Worker scaling and match extension](worker-cost.md) covers 1178–1184.
The new 573 DLL preserves 548's packed bytes. It won 18/18 single-worker
development encode pairs. On 20 workers the full medium batch did not
confirm the improvement seen in the integrated driver. Keep both DLLs
and the frozen Silesia measurements. Production remains at 1064.

[Address restoration, selection and the Silesia check](inverse.md)
covers 1166–1177. Staging the next opcode mask reduced the isolated
inverse pass by 31.4%. A density check in 548 avoided two size losses.
On [Silesia](results/silesia.csv) 548 saved 394,513 bytes vs 285 but
remains 53,836 bytes larger than production 1064. It misses the
size and speed gates at both worker counts. Keep 1064 in production.
The new research DLL and the driver share filtered.hpp.

[Candidate verification and relative targets](verification.md) covers
1158–1165. On 610 MB of executable-heavy development input, 488 saved
8,736,011 bytes vs 420 and reduced single-worker encode time by 5.92%.
Parallel encode tied. Decode time increased by 14.39% and 21.67%.
Keep the experimental wrapper isolated and preserve 420, production
1064 and the frozen Silesia results. Raw [one-worker](results/1165/one.csv)
and [20-worker](results/1165/multi.csv) results include the warmup.

[Match history and compact text indexing](history.md) covers 1149–1157.
420 saved 473,251 bytes and 8.54 MiB of peak working set on easy at
20 workers. A separate 44 MiB source check saved 86,286 bytes. Other
routes were unchanged. Retain 345 and 420 as research controls, with
production 1064 and Silesia baselines untouched.

[Match value and entropy block boundaries](boundaries.md) covers 1143–1148.
Removing whole classes of short matches increased size. The AVX2 splitter
345 saved 177,640 bytes on the four development sets and 56,370 on a
separate 164 MiB check. The DLL subset grew. Keep 316 and 345 for further
research. No change to production 1064 or the frozen Silesia comparison.

[Parallel scaling and scratch memory](scaling.md) covers 1138–1142.
316 saved about 0.5 MiB per worker at identical output on the checked
inputs. Ordering by estimated cost helped two mixed layouts in a
custom driver. No new Silesia run or change to production 1064.

[Short keys and index collisions](collisions.md) covers 1131–1137.
285 reduced size on the four combined development sets and three
separate SDK and documentation samples. Its 68,810,232-byte Silesia
result still misses the level 4 threshold and all level 1 speeds.
Keep 1064 in production. Use 285 alongside 232 as the next controls.

[Candidate pricing and compact indexes](selection.md) covers 1123–1130.
278 saves 972,981 bytes and cuts encode time at both worker counts on
the four development sets. It loses on parallel decode and grows on
two separate SDK samples. Retain 232 as control and 1064 in production.

[Match cost and incremental verification](match-cost.md) covers 1118–1122.
232 retains 214's encoder. Its incremental verification reduced decode
time on the four development sets by 4.1% at one worker and 9.5% at 20.
Use 232 for subsequent research. The production version remains 1064.

[Sparse search, copy and checksum fusion](flat.md) covers 1113–1117.
214 was the previous checked development control. It improves the four-set
test over 195 at identical output. It missed the Silesia gate. Keep
1064 in production.

[Read scheduling and exact six-byte indexing](index.md) covers
1108–1112. Keep 195 for further experiments. It reduced encoding time
at identical output vs 179, with higher peak memory. Retain 1064.

[Short match visibility and two-sided verification](probe.md) covers
1104–1107. The two new checked parsers reduce size but miss the speed
target on the full development sets. Retain 1064.

[Short references, distance coding and SIMD bit permutations](short-references.md)
covers 1099–1103. Even free selection of the smallest result per block
misses the size threshold on all three development samples.

[Match accounting and hybrid parser experiments](coverage.md) covers
1090–1098. The checked hybrid is still experimental. Keep AST 1064.

[Block selection, address normalization and sparse matching](frontier.md)
records 1082–1087, including the literal coding interaction in Zstd fast.
[Automatic selection and the Silesia decision](adaptive.md) covers
1088–1089, the four full development sets and the independent codec test.

## Frozen Silesia target

Use the existing 211,947,520-byte silesia.tar, SHA-256
a667bac80089b3d04d5496772149e632f0758974b0579d743cd8d6e5e0d63eb2.
On NL Desktop (Core Ultra 7 265K) run the same optimized lzbench,
SHA-256 20eebb21b2bc03bfa84a91fde4170cb5bb38d0e7b10bde0a402592b2527f58cf.
Use 4 MiB blocks, -x -t0,0 -i1,1 -I1 -o4 -qq, affinity 1 for -T1 and
FFFFF for -T20. Timing excludes file I/O. The harness compares all
decoded bytes. Report both worker counts separately. Require one
automatic configuration to beat all three strict thresholds per row.

| Workers | Smaller than Zstd 4 (bytes) | Faster encode than Zstd 1 (MB/s) | Faster decode than Zstd 1 (MB/s) |
|---|---:|---:|---:|
| 1 | 65,436,305 | 718.39 | 2,267.24 |
| 20 | 65,436,305 | 9,620.86 | 24,859.84 |

[Raw measurements with corrected DLL labels](results/silesia.csv).
Level 1 is the frozen 948 measurement. Only level 4 was added in 1080.
The optimized lzbench executable reports Zstd 1.6.0. Its FW3 label is
hardcoded to 948. In 1080 the loaded DLL is the original adapter rebuilt
against 1064 (SHA-256 0800d157ade252416474678c05fd4d8ffec9e5c654acc30e8e276c88eb68d5d9).
In 1081 the DLL is model 21 (0c9a6c13f0b52f9cb37c21c7b9abbec6dc63e90e3ad5ddf0f78d124d3e800a98).
Neither passes. These are single runs on different occasions. Block sizes
include each codec's own decoding information. lzbench supplies the common
block boundaries externally. This is a codec test, not an installed GUI or
standalone multi-file archive comparison. Keep Silesia out of model tuning.

## Reproduction

MSVC x64 Release, AVX2, C++20. Use an x64 developer prompt. Point DEPS at
the unmodified dependency source directories pinned in ../ast-engine,
LZBENCH at the checkout eaf76989b640d3de83f6e2e56b2ab1273a30e350, and
AST_BUILD at the existing Release 1064 pipeline library build. The lab
uses a separate stock Zstd 1.5.7 build without the AST parser and without
assembler. These development results must not replace the faster optimized
lzbench target. Use a scratch build directory under AST Bench/Temp.

    cmake -S . -B <scratch> -G Ninja -DCMAKE_BUILD_TYPE=Release -DDEPS=<deps> -DLZBENCH=<lzbench> -DAST_BUILD=<build>
    cmake --build <scratch>
    ctest --test-dir <scratch> --output-on-failure
    ast.exe 0 sample.bin
    comp.exe 1 sample.bin
    lab.exe 21 sample.bin

For the frozen lzbench ABI compile bench.cpp with LAB_ONLY and LZBENCH_DLL
as a DLL, using the local 948 codecs.h and linking stock.lib. Use the
adapter only with trusted benchmark inputs. No changes to production.
The snapshot in AST Bench/research1075/AST1064-source.zip has SHA-256
88e483a0ff73e7e6064511eb0514d260ac698fde9cc7cfd44a474de8d8825327.
That directory also holds the exact local build commands, input generation
scripts, initial model revisions and original CSVs. Model 10 changed from
automatic dictionary interpretation in 1076 to raw prefix in 1077. The
four measured sizes agreed. No external dictionary is needed.

## Single-file screen

[Results](results/screen.csv) include every byte, elapsed ms, peak process
working set in bytes before encoding, after encoding and through decode,
and bytes saved per encode ms. Peaks include touched source, packed and
restore allocations, executable and any codec state. They are cumulative
process peaks, not decoder-only allocation sizes. No disk time. Each run
starts a process, one worker, CPU 0. An explicit byte comparison follows
timing. AST 1064 includes a complete single-file archive with index and
materialized output. Other codecs have a 24-byte frame (magic, method ID,
length, XXH3), plus native payload and any parameters. This affects small
inputs and AST restore timing. Model 21 adds a method byte. Its mode 1 is
stock Zstd 1, not an independent gain. IDs are experimental controls only.

Development inputs are the first 4 MiB of files 0000 to 0003 concatenated
in that order in each fixed set. See results/dev.txt and results/stats.txt.
The screen tests 16 MiB per class, not the whole 610 MB sets. 1075–1078
ran once per case and 1079 three times. All desktop rows use the 265K.
A separate check on the i7-12700H uses sorted Git usr/share Vim scripts
and sorted Audacity DLLs capped at 16 MiB per concatenation, frozen before
training the selector. See results/reserved.txt. Three repeats for each
method. These two files are now spent as blind tests.

| IDs | Test |
|---|---|
| 0 | 1064 |
| 1,2,3,4 | Zstd 1, Zstd 9, LZ4 default, Brotli 6 |
| 5,6,7 | LZMA2 5, PPMd8 order 9 / 32 MiB restart, ZPAQ method 3 |
| 8,9 | Order 1/2 residual prediction, separate four planes of relative branch targets |
| 10,11,12 | Voted 128 KiB prefix, independent 128 KiB, independent 1 MiB |
| 13,14 | Previous page, vote with previous-page fallback |
| 15,16 | Sample one window in eight, force 18-bit window |
| 17,18,19,20 | 256/512/1024 KiB pages, 128 KiB with narrower sketches |
| 21 | Uniformity, sampled word recurrence and text density select Store, stock coding or voted page |

## Evidence and next question

* 1070–1074 did not justify changing the prefix loop. In mirrored 1074
  placements the difference between controls and candidates was below 1%.
* 1076 predictor residuals disrupted useful exact matches. Medium grew
  to 10,041,349 bytes vs 8,212,139 for stock level 1. Branch separation
  reached 8,008,092 with extra scans on both encode and decode.
* 1077 medium independent pages used 8,248,152 bytes. The adjacent page
  reached 8,001,692 and the voted page reached 7,125,963. Increasing page
  size to 1 MiB lost most of that gain in 1078. Sampling less frequently
  hurt more than sampling fewer bytes at each position.
* On blind binaries model 21 saved 41,281 bytes over AST but cost about
  41% more encoding time. On scripts it saved time and added 161,809
  bytes. On Silesia it lost 4,497,500 bytes against 1064. Reject the
  global replacement. Uniform samples can miss structured regions.
* Next isolate the remaining cost by matching the same page boundaries
  with and without prefix setup. Test reusing actual match positions
  across pages instead of building a whole new dictionary per page.
  No candidate is promoted on the strength of a single favorable input.

