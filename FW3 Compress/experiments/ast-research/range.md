# Recent-distance SIMD decoding and code ownership

1609–1621. Research frame DLLs on the local Core i7-12700H, Clang x64
target alderlake. Memory-resident inputs. The preprocessor, Slot search,
command writer, packet format and file scheduler are unchanged. Frame
sizes include headers, digest, maps and any embedded dictionary. The
bench supplies the frame lengths. No desktop, Silesia or competitor
runs. No installer or production edits.

## Where does the time go?

[1609](results/1609.csv) adds timing boundaries to 1596. One warmup
plus three measured passes on logical CPU 0. Sum the median times per
frame, in ms. The read time contains table loading and symbol reads.
The instrumentation itself costs time. The two other classes do not
take the private command path.

|610 MB|Decode|Read|Load|Symbols|Resolve and copy|
|---|---:|---:|---:|---:|---:|
|Easy|224.601|89.391|25.466|63.536|102.415|
|Medium|612.706|164.091|30.614|133.018|215.143|

[1610](results/1610.csv), [1611](results/1611.csv) and
[1612](results/1612.csv) capture actual commands, reconstruct
the streams from their resolved distances, check the section totals
against 1533 and replay each method in rotating order per section.
Check every byte against sequential overlapping copy and compare
both frame restores with the input. This is a hot section screen
with one observation per method per section. The frame comparison
below is the acceptance test.

* 1610 mode 34 resolves ranks during ANS read and validates totals
  before copying. On medium, copy falls from 218.49 to 135.31 ms,
  but reads rise from 168.06 to 264.58 ms. The combined cost grows.
* 1611 holds the last three distances and one empty lane in an XMM
  register. Insert an explicit distance in lane four and use one of
  four byte permutations to update the history. The shuffle clears
  lane four. The low lane supplies the distance. At the same initial
  copy width, medium execution takes 195.09 ms with branch selection,
  153.89 ms with explicit conditional moves and 144.50 ms with
  insert and shuffle (1000, 1002 and 1003).
* 1612 mode 1691 uses that history and 32-byte literal and match
  strides. Start with 64 bytes if remaining output capacity minus
  literals exceeds 21 bytes per command, otherwise 32. This heuristic
  can overestimate actual matches. Every copy still checks the
  remaining input and output, prior distance and overlap. Short
  repeating runs and tight tails use the bounded fallback. Total
  read plus execute falls from 194.63 to 167.98 ms on easy and
  391.33 to 303.35 ms on medium. A 96-byte start failed to improve
  the combined result. Mode 1563 saves another 1.95 ms on easy but
  costs 10.75 ms more on medium.

## Integrated build

[1613](results/1613.csv) runs Fast<691> between guard pages at both
ends of the buffers. 654,474 valid cases match a bytewise expansion.
1,882,622 invalid lengths, capacities and first distances fail.
[1614](results/1614.csv) integrates that path under CMD_SPAN=691.
All 584 frames match the independent reconstruction from 1489,
and modified digest and truncated packet probes fail. The history
operates only on ranks from the existing bounded command reader.
The CPU target and guard checks are specific to these research builds.

[1615](results/1615.csv) rotates 1489, 1596 and 1614 on the two
classes which execute private commands. One warmup, three single
and six parallel rounds. 9,636 timed and warmup frame restores,
plus cross-reads of the two private streams. Times are medians
in ms. Deltas are medians of paired changes in elapsed time.

|Class|Workers|1489 decode|1596 decode|1614 decode|vs 1596|Wins|vs 1489|
|---|---:|---:|---:|---:|---:|---:|---:|
|Easy|1|226.415|238.885|220.674|−5.86%|3/3|−1.43%|
|Easy|20|36.849|36.748|37.066|+0.97%|2/6|+2.58%|
|Medium|1|528.933|650.562|568.787|−12.84%|3/3|+6.42%|
|Medium|20|65.400|74.401|68.694|−6.30%|6/6|+4.08%|

Encode time vs 1596 moved −4.30%, +0.84%, +0.26% and +0.72% in
the same order. No change to the encoder algorithm. Treat these
as timing or code layout effects. The new build remains 4.15–7.67%
slower to encode than 1489. [1616](results/1616.csv) measures
medium process peak working sets including buffers. 1596 and 1614
use 604.402 and 604.398 MiB at one worker, 885.852 and 886.281
MiB at 20. [1617](results/1617.csv) checks 768 sections, 3,834
invalid section probes, 6,128 bit flips and 171 guarded frames.
All 393 digest, truncation and tag errors on 131 private frames fail.

Single-worker file panels, six observations after warmup, sum of
median decode times per frame. No size differences. The 36-file
panel was frozen after choosing 691. Hash exclusions prevent exact
reuse but related files may still occur in development toolchains.

|Panel|Files|Frames|Input bytes|1596 ms|1614 ms|Time saved|
|---|---:|---:|---:|---:|---:|---:|
|[1618](results/1618.csv) mixed, replay|52|61|108,897,941|82.769|71.531|13.58%|
|[1619](results/1619.csv) DLL, LIB, TTF, fresh|36|40|50,653,166|38.873|33.972|12.61%|
|[1620](results/1620.csv) text, replay|50|51|29,213,591|12.955|11.450|11.62%|

## Independent processing by stage

[1621](results/1621.csv) parses all 584 freshly restored 1614 frames.
The checker reconciles every section with [1533](results/1533.csv),
the [1596](results/1596.csv) control and the corresponding [1589](results/1589.csv)
Slot search rows. 292 frames carry private commands. The four sets
have 1,000 files each in the archive test. File counts cannot be
inferred from the 4 MiB frame route in the separate RAM benchmark.

|Input|FW3 coded|Standard coded|Direct|Framing|FW3 / coded|FW3 / output|
|---|---:|---:|---:|---:|---:|---:|
|Easy|49,670,443|1,390,854|73,348|18,997|97.28%|97.10%|
|Medium|223,295,349|162,751|7,173,000|25,157|99.93%|96.81%|
|Hard|2,373,156|1,552,729|590,920,581|5,520|60.45%|0.40%|
|Random|0|0|610,000,000|1,898|undefined|0%|
|Total|275,338,948|3,106,334|1,208,166,929|51,572|98.88%|18.52%|

116,246,607 bytes are private commands. 159,092,341 are private
literal sections, dictionaries and sparse records. The equivalent
1489 standard-command configuration shares the private literal
path. Changing the commands saves 858,840 bytes in 1,487,522,623.
This comparison isolates command coding alone.

The [archive input ledger](short.md) attributes 735,974,836 bytes
to FW3 reference removal and paired search on production control
1064. This is 30.16% of 2.44 GB or 55.51% after excluding AST Store.
The separate Orbit experiment reaches 53.50% or 98.45%. The Slot
search used here covers 1,312,274,688 bytes in the RAM frame plan
including data that can later be copied. These denominators differ.
No percentage here measures authorship, invention, CPU share or
contribution to savings. Zstd still supplies state, sequence storage,
length classes, framing, fallback literal coding and block logic.
ANS and LZ are established methods.

## Decision and reproduction

Keep 1614 as a decoder candidate and preserve 1596 as the control.
Medium still trails 1489. Next isolate interleaved symbol transitions
while holding the writer and bounded copy path fixed. Easy parallel
decode needs a separate check before promotion. No Silesia inference.

Use the [build layout](run.md) and saved br<ID>.cmd and lab<ID>.cmd
in AST Bench/research1075/<ID>. SHA-256 for the DLLs follows.

* 1596 38D06E2BE4E75AB3EC4FECEC463BAEC7AB45FD9D1BB93B7A6A96F519B1248202
* 1609 1B2C21BD22D373FA42E71B535AB60656B490CD15B7C66B3CB2CE0D748FCBB2EC
* 1614 5BE848A7B4CEE94DEEFF03DA66EB13B39FFB629C0B3D47A8146E05D559A3C372

Use rank<ID>.exe for 1609–1614 and 1621 with stdout saved to
results/<ID>.csv. 1609–1612 take Baseline and DLLs 1596, 1609.
1613 takes no arguments. 1614 takes Baseline and 1489, 1614.
1621 takes Baseline and 1614. Verify with
`py -B range-check.py results/<ID>.csv`.
For 1615–1620 follow [the batch and panel procedure](join.md)
with 1489, 1596, 1614. Use manifests 1524, 1619, 1607 with
659, 1596, 1614. Verify with weave-check.py, appending the
1615.raw path for the batch run. Check file hashes before and after.
