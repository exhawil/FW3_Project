# Restoring match commands in a single pass

1534–1548. Local i7-12700H, in-memory, up to 4 MiB per frame, original
length supplied by the harness. No competitor measurement, desktop
access, Silesia tuning, production edits or installation. Continue
[the 1528 writer](emit.md). The wire and encoder are unchanged.

## Measuring execution on the actual commands

[run-screen.cpp](run-screen.cpp) reads packets produced by 1528.
The 1534 instrumented decoder exposes each completed list after the
entropy decoder and before its distance pass. Preserve the actual
available history, literal lengths, destination capacity and terminal
literals. For each section build a reference by interpreting each
rank and copying a byte at a time, including overlaps. Replay 16
functions in rotating order, resetting scratch and checking output
against that reference outside the timed interval. Also check both
complete frame restorations against the original. CPU 0, one pass
per variant. Timings include validation inside each routine. They
exclude setting up scratch, expanding entropy codes and checking the
result. The source and destination are warm. Treat these as screens.

|Class|Sections|Commands|Overlap|Match >16|Literal >16|Recent rank|
|---|---:|---:|---:|---:|---:|---:|
|Easy|5,194|15,618,575|76,296|7,232,063|134,682|1,846,008|
|Medium|6,273|32,442,677|286,640|4,639,621|2,800,529|10,267,622|

The other two classes have no local command sections. Their frame
bytes and restorations remain checked. Overlaps represent 0.76% of
the commands here. Keeping a general copy path for these rare cases
allows a simpler common loop.

### 1534 and 1535

[run-copy.hpp](run-copy.hpp) takes decoded lengths and ranks. 1534
uses the low four mode bits for inline distance resolution, requiring
a distance of at least 16 on the short path, a fixed-size copy of a
short gap on fallback, and vector replication of overlapping patterns.
Mode 0 is a local implementation of the 1528 policy. In 1535 the first
three rows repeat modes 0, 1 and 13, then modes 16–28 follow in order.
These use fixed initial copies of 16, 32 or 48 bytes or a 16-byte
prefix with a library tail. Modes 16–19 restrict the common loop to
short gaps. Modes 20–23 also copy longer literal runs in vectors,
24–27 use a library tail for those runs. Mode 28 separates the rank
pass again. Wall time summed over sections in milliseconds.

|Test|CSV mode|Executor|Easy|Medium|
|---|---:|---:|---:|---:|
|1534|0|0|149.929|264.005|
|1534|1|1|144.801|261.918|
|1534|5|5|132.697|241.716|
|1534|13|13|137.762|219.290|
|1535|0|0|151.148|270.510|
|1535|7|20|134.226|224.107|
|1535|8|21|113.578|214.839|
|1535|9|22|102.612|219.853|
|1535|13|26|101.189|226.171|
|1535|15|28|143.120|248.696|

Mode 22 had the lowest combined time over both sets among these
choices. This selection was made before the guard fix. Do not use
these microbenchmarks as evidence for the final binary's speed.

## Failure, correction and checks

1536 integrated mode 22. The ordinary 584 packets, 1537 queue,
1538 memory, 1539 frame guard and 1540 real-file replay passed.
**Reject 1536.** In 1541 a more specific protected-page test caught
an out-of-bounds literal load. Prior length 3, rank 6, match length
3, empty literal gap, 15 trailing literals and 47 spare output bytes.
The original guard accepted 15 readable bytes because the gap was
empty, yet issued a 16-byte load. The minimized case exited with
-1073741819. Keep the original sources and failure log for diagnosis.

1542 checks the corrected executor. The first load requires at least
16 readable bytes even with an empty gap. For a nonempty gap allow
15 extra bytes beyond its end. Reserve 47 extra output bytes for the
initial three 16-byte match copies. Each source starts at least 16
bytes behind for longer matches. For smaller distances the match must
fit within the available period. Fall back to a bounded copy or a
doubling expansion otherwise. Preserve the per-command distance check
against bytes already available, and all terminal bounds checks.

[run-guard.cpp](run-guard.cpp) tests both ends of a protected region,
capacities around copy boundaries, short periods, maximum counts,
large gaps, trailing bytes and mixed random chains. The minimized case
now exits successfully. 654,474 valid executions and 1,882,622 required
errors pass, including checks on adjacent bytes beyond a deliberately
shortened output limit. This is a targeted test, not release certification.

1543 is the fixed uninstrumented binary. SHA-256
`A1AB02CDD7A3CEE4EF385CE72ABF35B2DCE5085071F52EEBF777ADAC41D4CDFC`.
All 584 regenerated packets and original bytes match. Total output
1,486,663,783 bytes, identical to 1528. Require rejection on digest
damage and truncation for every frame.

## Whole path

[1544](results/1544.csv) uses one warmup, three single-worker and
six parallel rotations of 1489, 1528 and 1543. Queue wall medians
in ms for 610,000,000 bytes. The last two columns compare 1543 with
1528 within each measured rotation. They give the median relative
change and how often 1543 was faster. 9,636 restores and 584 extra
cross-reads. Require full byte equality between 1528 and 1543 packets.

|Class|Workers|Op|1489|1528|1543|Paired change|Wins|
|---|---:|---|---:|---:|---:|---:|---:|
|Easy|1|Encode|552.518|624.378|614.431|−2.03%|3/3|
|Easy|1|Decode|223.293|281.693|234.901|−16.87%|3/3|
|Easy|20|Encode|65.907|71.434|70.006|−1.80%|4/6|
|Easy|20|Decode|35.762|37.031|36.511|−1.40%|4/6|
|Medium|1|Encode|1441.435|1565.807|1556.488|−0.71%|3/3|
|Medium|1|Decode|517.368|663.616|627.096|−5.50%|3/3|
|Medium|20|Encode|183.017|202.628|195.214|−3.77%|5/6|
|Medium|20|Decode|64.953|78.506|74.436|−4.60%|5/6|

Do not credit differences in encoding time to a decoding change.
The easy parallel difference is small and inconsistent. [1545](results/1545.csv)
measures one fresh process per configuration. Peak working set in
MiB for 1528 and 1543 was 604.402 for both at one worker and 885.867
vs 886.320 at twenty. No new scratch arrays in this path.

[1546](results/1546.csv) repeats the section and frame guards. 768
sections, 3,834 required errors, 6,128 mutation probes, 171 complete
frames and 393 required frame errors. The full-frame tests alone
missed the original overread. Keep the small-buffer test alongside them.

## Real files

After freezing 1543, replay the 52 files in hold1524.csv and select
60 more with [run-hold.ps1](run-hold.ps1). The new manifest excludes
SHA-256 matches in other hold manifests. None of the 4,000 development
files have a matching size. Shared fragments remain possible. Check
file hashes before and after each run. Single worker, one warmup and
six rotations of 659, 1528 and 1543. Compare each 1543 packet against
1528 and compare each restored buffer with the original. Times are
sums of frame medians in ms. The sizes in the table include all
internal coding metadata. The two command writers are byte-identical.

|Panel|Frames|Raw B|Packed B|1528 encode|1543 encode|1528 decode|1543 decode|
|---|---:|---:|---:|---:|---:|---:|---:|
|[1547 replay](results/1547.csv)|61|108,897,941|28,630,161|221.572|222.630|91.207|82.456|
|[1548 new](results/1548.csv)|63|63,935,536|16,593,696|130.296|130.565|56.063|51.294|

Across 2,604 verified restores, both panels improve in decoding.
On 1548 the decode sums for 1528 and 1543 in ms are 9.394 and 8.765
for DLL, 12.206 and 11.578 for EXE, 16.751 and 15.486 for libraries,
9.121 and 8.651 for fonts, 8.590 and 6.814 for XML. The unchanged 659
adapter still decodes that panel in 39.382 ms at 16,917,534 bytes.
This sample is dominated by development tools and Windows binaries.

Keep 1543 as the private command-stream reference. Do not promote it
to production. The medium decoder still takes 21.2% longer than 1489
at one worker. Next isolate the dependency between transition widths
and the next bit window. Prior lane experiments show that simply
adding states or repeating a batch-size sweep is unlikely to help.

## Reproduction

Use the matching snapshots under AST Bench/research1075 and the
[1528 setup](emit.md). Compile DLLs with br<ID>.cmd and drivers with
lab<ID>.cmd. Save stdout to results/<ID>.csv unless specified.

* 1534 and 1535 run rank<ID> with Baseline, duo1528.dll and the
  instrumented duo1534.dll. 1536 and 1543 run with Baseline,
  duo1489.dll and the corresponding new DLL. 1541 is a recorded
  failed run with no CSV. See 1541/failure.log in the archive.
  1542 runs rank1542 and rank1542probe without arguments. The
  minimized probe only checks for a successful exit. Only rank1542
  writes CSV. Use `py -B run-check.py results/<ID>.csv` for the CSVs.
* 1537–1540 are the retired evaluation. Use 1544–1547 for the fixed
  build. Follow the 1529–1532 commands with IDs 1489, 1528, 1543 for
  batch and memory, 1543 for edge, and 659, 1528, 1543 for real files.
  1548 repeats the real-file command with paths in hold1548.csv.
  Use `py -B weave-check.py results/<ID>.csv` with the corresponding
  raw path appended for 1537 and 1544. Verify the fixed executor
  with the current guard before any further speed comparisons.
