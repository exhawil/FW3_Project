# Short distance ranks and coverage of the private codec

1665–1679. Core i7-12700H, Windows x64, four RAM classes of
610,000,000 bytes each, 4 MiB frames. As in [Link](link.md), the
driver supplies input lengths. The totals include all emitted frame
bytes. Keep 1635 and 1655 unchanged. No desktop, Silesia, competitor,
archive scheduler, production or installer changes.

## How much does FW3 actually reconstruct?

[1679](results/1679.csv) restores each 1670 frame with the DLL and
compares all bytes to input. Separately, fold-read.cpp reads the
encoded commands with the Windows table reader instead of Pulse,
parses literal lengths, decodes Wide sections and totals sparse copies.
Count each byte written to the intermediate stream once, before inverse
transforms. A match copied from an earlier literal counts as a match
only. RLE, standard matches and standard coded literals count as other.
Raw blocks, literal runs stored verbatim, and sparse gaps count as
direct. Check the sums per frame, including independent match totals
from 1589 mode 0 and the 1677 output inventory.

|Class|FW3 match|FW3 literal|FW3 sparse copy|Direct|Other|FW3 / input|
|---|---:|---:|---:|---:|---:|---:|
|Easy|592,544,433|14,135,103|0|73,348|3,247,116|99.46%|
|Medium|424,701,580|177,748,203|0|7,173,000|377,217|98.76%|
|Hard|0|0|13,864,852|590,920,581|5,214,567|2.27%|
|Random|0|0|0|610,000,000|0|0%|
|Total|1,017,246,013|191,883,306|13,864,852|1,208,166,929|8,838,900|50.12%|

1,222,994,171 of 1,231,833,071 non-direct bytes come from private
methods (99.28%). This is a classification of the representation,
independent of CPU time, novelty and incremental savings.

[1677](results/1677.csv) counts compressed bytes instead, using the
same rules as [1621](range.md). 116,070,945 private command bytes
and 159,092,341 private literal, dictionary and sparse record bytes
give 275,163,286 of 278,269,620 coded bytes (98.88%).
Add direct bytes and 51,572 framing bytes and the share is 18.51%
of 1,486,488,121. Every field except private tag, command bytes and
packet length agrees with 1621. 292 frames carry private commands.
Only 54 of those contain zero standard coded bytes under this rule.

[1678](results/1678.csv) counts distinct nonempty mapped source lines
seen by Clang after preprocessing the six rebuilt translation units
with the 1670 flags. The local lab files account for 5,698 lines
across 52 files, including scaffolding and templates. Two generated
files combining Zstd and local edits have 7,098 lines. Unmodified
Zstd inputs have 4,128, xxHash 1,658 and the benchmark ABI 266.
This excludes the 24 precompiled objects, compiler and OS headers.
It also includes paths discarded later by the optimizer. It cannot
measure code authorship or give an engine-wide percentage.

FW3 implements Slot matching, token handling, private literal and
command formats, table construction, rank resolution and copy loops
on these paths. The research build still uses the Zstd context, block
machinery, length classes, literal fallback and other standard paths.
LZ matching and ANS are established principles. See [1383](short.md)
for the separate release 1064 archive input attribution. That study
assigns 30.16% of file bytes to FW3 references or search, 55.51% when
excluding Store. The units and scope differ from the RAM results.

## Decoder isolation

[1665](results/1665.csv) compresses once with 1635, rotates all six
orders of 1635/1655/1656 readers on CPU 0, moves output by cache lines
and checks every restore. Warm all 584 frames once per reader and
measure six rounds for easy and medium, 7,008 restores including
warmups. Median summed times in ms and million thread cycles follow.

|Class|1635|1655|1656|
|---|---:|---:|---:|
|Easy|201.681 / 536.877|204.342 / 543.312|204.142 / 541.933|
|Medium|521.716 / 1388.301|526.092 / 1396.694|526.456 / 1394.677|

The two builds cost more cycles in all 24 paired rounds. Wall time
increases in 23. Changing the preceding encoder cannot fully explain
the effect. The differences are small and the cause is unresolved.

## Finding low-cost changes

[1666](results/1666.csv) compares 32 predicted costs on 11,875
sections and 48,295,034 commands from the 1489 control. Include
frequency headers, residual bits and normalized probability costs for
offset and match tables. Mode 1 splits ranks 2 and 3, saving an
estimated 59,358 / 85,117 bytes on easy / medium. Mode 7 changes
gap classes too and predicts 40,186 / 110,262. The aligned distance
classes at modes 12–23 cost more on both sets. Splitting match contexts
and conditioning distance on match size were inconsistent.

[1667](results/1667.csv) writes and reads real commands, checking
both lengths and the full rank stream. The first three ranks are
recent distances. Ranks 4–7 are explicit distances 1–4 when absent
from history. The direct codes carry no bypass bits. Larger ranks keep
the logarithmic buckets. The four distance tables grow from 23 to
27 symbols at cut 3. Actual byte differences vs cut 1 follow.

|Direct ranks|Easy|Medium|
|---:|---:|---:|
|3|−59,061|−84,774|
|7|−60,173|−115,489|
|15|−41,972|−93,779|
|31|+43,672|+34,222|

[1668](results/1668.csv) tests a separate hypothesis, assigning 256
states using marginal coding gains. Modes 1–6 use payload correction,
header-aware correction, floor start, up to four header-aware exchanges,
payload-only exchanges and offset-only header correction respectively.
Mode 4 saves 45,897 bytes but costs 159.58 / 288.45 ms of writer time
vs 139.11 / 262.01. Reject it. Mode 7 keeps cut 3, moves masking to
the reverse pass and compares the rank directly to 7. Its writer
takes 148.71 / 282.65 ms. These are single section sweeps, with
rotated order. The full frame tests determine the decision.

## Integrated validation and decision

[1669](results/1669.csv) uses the separate writer. [1670](results/1670.csv)
combines cut 3 with 1655's direct tokens from Slot. Both use research
tags 232/233. Each matches the reconstructed packet from 1489 on
all 584 frames, including the uninvolved hard and random classes.
Only the command changes predicted by 1667 reach the final packets.
The total saving is 175,662 bytes vs 1635 and 1,034,502 vs 1489.
Modified digests and truncations fail. [1673](results/1673.csv)
tests 768 guarded sections, 3,834 invalid probes, 6,128 bit flips
with two readers and 171 guarded frames. All 393 deliberate digest,
length and tag errors on 131 private frames fail.

[1671](results/1671.csv) rotates the three arms with one warmup,
three single and six parallel passes, 9,636 restores including
warmups. Both new writers agree byte for byte and cross-read. Old and
new private tags are rejected across the format boundary. Times are
medians in ms. Percentages use median paired elapsed time changes.

|Class|Workers|Operation|1635|1669|1670|1670 vs 1635|Wins|
|---|---:|---|---:|---:|---:|---:|---:|
|Easy|1|Encode|596.876|612.969|597.052|−0.27%|2/3|
|Easy|1|Decode|211.934|223.312|214.852|+1.38%|1/3|
|Easy|20|Encode|65.836|69.450|67.120|+0.36%|3/6|
|Easy|20|Decode|36.887|37.271|36.353|−0.13%|4/6|
|Medium|1|Encode|1549.418|1569.889|1494.359|−2.73%|3/3|
|Medium|1|Decode|555.097|560.547|554.600|−0.44%|2/3|
|Medium|20|Encode|188.807|195.092|189.558|+0.75%|2/6|
|Medium|20|Decode|70.325|69.151|68.879|−1.49%|6/6|

[1672](results/1672.csv) medium process peak working sets including
buffers for 1635 / 1669 / 1670 are 604.410 / 604.398 / 604.285 MiB
single and 886.449 / 886.551 / 883.902 MiB parallel.

Three existing validation panels, six rotated passes after warmup,
sum of median per-frame times. Check file hashes before and after.
These are reused validation sets. Silesia remains untouched.

|Run / manifest|Frames|Smaller / larger|Delta bytes|1635 enc / dec ms|1670 enc / dec ms|
|---|---:|---:|---:|---:|---:|
|[1674](results/1674.csv) / 1524|61|61 / 0|−28,644|207.293 / 70.180|205.594 / 71.041|
|[1675](results/1675.csv) / 1662|24|24 / 0|−3,631|52.463 / 18.319|53.038 / 18.248|
|[1676](results/1676.csv) / 1607|51|47 / 3|−3,238|35.874 / 11.574|35.844 / 11.667|

Retain 1670 as the smaller experimental format. Parallel encode and
easy single decode still need work. Do not promote or replace 1635.
Next isolate rank classification during match emission with identical
1670 packets and compare against the 1655 writer before changing more
tables. No Silesia speed or size inference.

## Reproduction

Use [run.md](run.md) and the per-ID snapshots in AST Bench/research1075.
Build with br1669.cmd and br1670.cmd. SHA-256 follows.

* 1669 D9C511634FEC1484898D83067E28AF6FD280F9C258CE5C1594B076CDA664A88E
* 1670 91A581C2152BD70F8ACDC6042949C0ED72E93B1E8F5AD421C47DB472A8DD1CFE

Use lab<ID>.cmd and redirect rank<ID>.exe output to results/<ID>.csv.
1665 takes Baseline then 1635, 1655, 1656 DLLs. 1666–1668 take Baseline
and 1489. 1669–1670 take Baseline, 1489 and the corresponding DLL.
1677 and 1679 take Baseline and 1670. Run
`py -B fold-check.py results/<ID>.csv` on these outputs.
1678 runs lab1678.cmd directly with the 1670 scratch sources present.
For 1671–1676 use [join.md](join.md) with IDs 1635, 1669 and 1670
and the three manifests above. Use weave-check.py with 1671.raw as
the second argument for 1671. Preserve each writer snapshot, as
1668 alters residual placement without changing the 1667 bytes.
