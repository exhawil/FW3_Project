# Independent length alphabets for short matches and gaps

1691, 1693–1704. Research-only frame codec, Clang for x64 on the
i7-12700H. Keep the frame plan, selection, search decisions, outer
digest and literal coding fixed. The harness supplies frame lengths.
No changes to Silesia, shipping code, archive I/O or competitors.

## Optimize a tree instead of adjusting one cutoff

[1691](results/1691.csv) recovers commands from 1489 after byte
verification. Use the easy and medium sections which enter the
private wire. Split frames by index parity before gathering any
statistics. In each nonempty section count every aligned power-of-two
interval over [0,256), independently for gaps and for matches minus
three with and without a preceding gap. Keep nine logarithmic classes
above 255. Every model must still represent the full [0,131072)
range, including lengths absent from the sample.

For an interval with n events, table population N and interval width
2^w, approximate the normalized frequency by s = round(256n/N), with
at least one state per present symbol. Estimate payload as
n(w + log2(256/s)). Add the serialized frequency cost
2 floor(log2(s+1)) + 1 and charge (Ns/256 − n)/ln(2) to penalize
using extra states. The last term sums to zero for a correctly
normalized table. The estimate does not include the effect of ANS
state placement and per-section byte padding.

[tier-check.py](tier-check.py) fits on the even frames only.
For each node and each allowed number of leaves retain the cheaper
of storing one interval or joining solutions for the two children.
Keep four gap classes and the first match class direct, cap the
short tree at 44 leaves. Enforce alignment so the low bits alone are
the residual. Try 0.5, 1 and 2 times the frequency header cost.
Odd frames are a development check, not a blind test after selection.
The new file panel below was assembled after building both DLLs.

[tier.hpp](tier.hpp) builds both directions from the selected widths
at compile time. A short lookup supplies symbol and width. Larger
values use bit width and an alphabet-specific constant. No per-file
selection, extra pass, or external dictionary is required. The fixed
layout is identified by a dedicated research tag. Existing ANS
headers still transmit the actual normalized counts.

## Real command bytes

[1693](results/1693.csv) rotates all 28 combinations in each section,
writes real streams and decodes every gap, match and rank. Check
every frame's control command size against 1667 cut 3. Mode is
gap option + 4 times match option. Options 0–3 are original, half,
unit and double header charge. For matches 4–6 use different
partitions for zero and positive gaps at those same charges.
Negative differences are smaller. Times are aggregate single-screen
writer or reader times for medium sections in ms.

|Mode|Easy even|Easy odd|Medium even|Medium odd|Total bytes delta|Write|Read|
|---|---:|---:|---:|---:|---:|---:|---:|
|0|0|0|0|0|0|284.23|196.18|
|2|−3,343|−2,909|−9,321|−14,635|−30,208|276.71|191.21|
|8|−6,534|−1,311|−34,842|−30,492|−73,179|281.76|189.22|
|10|−9,935|−4,268|−44,198|−45,126|−103,527|276.54|184.23|
|14|−185|+11,731|−40,588|−38,479|−67,521|280.14|184.53|
|22|−12,557|−8,251|−43,052|−43,988|−107,848|343.02|187.56|

Mode 22 spends 66.48 ms more on medium writes than 10 for only
4,321 more bytes saved across both sets. Reject it. Mode 10 uses
33 gap symbols and 42 match symbols, formerly 36 and 53. Both
match contexts keep separate frequency tables but share a mapping.
Above 255, the symbol is bit width minus one plus 16 (gap) or 25
(match). The private writer and two readers use the new mappings.
Zstd is still involved in other stages including standard blocks,
frame state and some literal sections.

## Frame integration

[1694](results/1694.csv) adds mode 10 to 1682. [1695](results/1695.csv)
uses the same writer with the separate literal buffer from 1681.
New private tags 234 and 235. The 584 frames per arm match independent
reconstruction from 1489 exactly. Only length coding changes the size
vs [1682](ticket.md). Check every delta against 1693. All frames
restore bytewise and reject a changed digest and truncation.

|Class|1682 bytes|1694 and 1695 bytes|Difference|
|---|---:|---:|---:|
|Easy|51,093,469|51,079,266|−14,203|
|Medium|230,540,768|230,451,444|−89,324|
|Hard|594,851,986|594,851,986|0|
|Random|610,001,898|610,001,898|0|
|Total|1,486,488,121|1,486,384,594|−103,527|

[1696](results/1696.csv) rotates 1682/1694/1695. One warmup plus
three single or six parallel rounds. 9,636 warmup and timed restores
including all arms. The two candidates produce the same packets and
read one another. Private streams fail across the tag boundary in
both directions. Wall medians in ms and median paired time changes.

|Class|Workers|Operation|1682|1694|1695|1694 vs 1682|Wins|
|---|---:|---|---:|---:|---:|---:|---:|
|Easy|1|Encode|590.744|600.400|594.367|+0.86%|0/3|
|Easy|1|Decode|218.927|213.246|215.629|−0.51%|2/3|
|Easy|20|Encode|65.015|65.294|65.974|+0.43%|2/6|
|Easy|20|Decode|36.018|36.102|36.005|−0.07%|3/6|
|Medium|1|Encode|1502.153|1550.869|1598.101|+3.28%|1/3|
|Medium|1|Decode|550.245|551.747|554.703|−1.01%|2/3|
|Medium|20|Encode|181.307|182.841|188.951|+1.14%|2/6|
|Medium|20|Decode|68.178|67.784|68.703|−1.24%|4/6|

[1697](results/1697.csv) reports medium peak process working sets
including buffers, 604.168 / 604.164 / 604.297 MiB single and
881.012 / 881.008 / 884.535 MiB parallel. [1698](results/1698.csv)
compares both readers on 768 guarded sections, 3,834 invalid probes
and 6,128 mutations. All 393 digest, tag and length probes on 131
private frames fail. [1702](results/1702.csv) also checks every
length from 0 to 131,071 in all three contexts before 18,834 guarded
writes. [1703](results/1703.csv) compares both DLLs on 714 guarded
frame/capacity combinations, including 71 insufficient capacities.

## File validation

Hash-check each manifest before and after. Six rotated passes after
warmup. Times are sums of per-frame medians, encode / decode in ms.

|Run|Frames|Smaller / larger|Delta bytes|1682|1694|1695|
|---|---:|---:|---:|---:|---:|---:|
|[1699](results/1699.csv) mixed|61|37 / 24|+2,074|205.644 / 71.029|205.669 / 71.241|207.867 / 70.862|
|[1700](results/1700.csv) fresh|55|50 / 5|−17,554|251.854 / 89.414|244.995 / 88.047|250.403 / 87.762|
|[1701](results/1701.csv) text|51|34 / 16|−14|34.992 / 11.451|34.898 / 11.469|35.007 / 11.452|

The [fresh manifest](results/hold1700.csv) has 48 files totaling
99,001,658 bytes, 12 each of .a, .dll, .exe and .sys. Exclude hashes
from all earlier hold manifests. This does not establish independence
from all possible related binaries. The old mixed panel grows because
17 of 20 .lib frames grow and the .lib group adds 6,463 bytes.
The text result is effectively flat. No file extension drives coding.

## Paired replay and decision

[1704](results/1704.csv) repeats the [1692](ticket.md) CPU 0
per-frame experiment with separate packet references for 1682
and 1694. Check every 1695 packet against 1694. Check all 6,132
timed or warmup pack/restore pairs bytewise. Median paired changes
in percent across six runs are below. Cache state and rotation
differ from the full batch.

|Class|Operation|1694 wall|1694 thread cycles|Cycle wins|1695 wall|1695 thread cycles|
|---|---|---:|---:|---:|---:|---:|
|Easy|Encode|+0.41|+0.08|1/6|−0.22|−0.39|
|Easy|Decode|+0.72|+0.25|0/6|−0.09|−0.13|
|Medium|Encode|+0.16|+0.21|0/6|+0.48|+0.88|
|Medium|Decode|−0.28|−0.15|5/6|+0.06|−0.02|

Keep 1694 as the compact candidate, 1682 and 1670 as speed
controls. No general replacement. The additional 103,527 bytes
saved are 0.037% of the two affected sets' combined packed size.
The smaller wire still increases medium encode cycles in all six
replays. Investigate why libraries lose by measuring the separate
frequency-header, bypass and normalized payload contributions for
each block. Compare that penalty with the cost of a block-level
choice before adding a selector. Keep panel 1700 as a replay only
from now on. No Silesia extrapolation.

## Reproduction

Use [run.md](run.md) with AST Bench/research1075/<ID>. Compile
br1694.cmd and br1695.cmd. The DLL SHA-256 values follow.

* 1694 D68FB38E9BA035F834BD05342BF639236D18570341DC0C2B66ABE0A9B6D6CABD
* 1695 8714F4E192F2A83784DC789007DBA26EC930EC5899F7B01A46B73CCB4B67DAE4

Compile each driver with lab<ID>.cmd. Save rank<ID>.exe stdout
as results/<ID>.csv. 1691 and 1693 take Baseline and 1489. 1694 and
1695 take Baseline, 1489 and their own DLL. 1702 takes no arguments.
1703 takes 1694 and 1695. Verify these via
`py -B tier-check.py results/<ID>.csv`. For 1696–1701 follow
[join.md](join.md) with 1682, 1694 and 1695, manifests 1524, 1700,
1607 and weave-check.py, appending the raw file path for 1696.
1704 takes Baseline, 1682, 1694 and 1695. Verify with ticket-check.py.

Recompile cmd-edge.cpp with the final headers for 1635 and 1682
using labold1704.cmd and labreg1704.cmd respectively. Each original
DLL passed 768 sections, 3,834 malformed inputs, 6,128 mutations,
171 guarded frames and 393 invalid frame checks. The two summaries
are old1704.csv and reg1704.csv in the 1704 evidence directory.
