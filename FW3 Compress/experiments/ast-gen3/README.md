# AST Gen3 experimental codec

Status: research only. The installed 1.1.77 application and .ast reader
stay unchanged. Use the lab CLI on trusted files. The .ag3 format is
private to this experiment, supports one byte stream, and does not carry
file names, attributes or timestamps. Checksums detect corruption and
do not authenticate the writer. Retain the original files.

## Storage reference

[NL Desktop direct I/O measurements](results/desktop-nvme/README.md) cover
single-drive and two-drive read/write workloads. Use them to interpret
file performance separately from the in-memory codec tests.

## Components

* [Planner](plan.hpp) probes unsigned 32-bit progressions modulo 2^32,
  arbitrary byte periods up to 65,536, and adjacent repeated page samples.
  AVX2 screens two byte positions before testing candidate offsets. Seven
  distributed comparisons gate the full check. At most twelve matching
  prefixes enter that gate. A miss falls through to the general codec.
  Confirm all periodic bytes and all arithmetic terms before committing.
* [Engine](engine.hpp) stores the seed once for a cycle and the start and
  step for a progression. A sparse repair stream stores absolute byte
  positions with replacement values, predicting from the restored byte
  one period back. The encoder caps this representation at 1/32 of input.
  Page edits are exact backward copies. Confirm hash hits with byte
  comparisons, merge consecutive references and encode the gaps together.
  Direct packets reuse the raw digest and bytes already written by Duo.
  New transforms have no external dictionary. Their scalar logic is C++20.
  [The Windows bridge](duo_win.hpp) binds the installed Gen2 engine for
  general packets. The prototype as shipped requires that DLL and AVX2.
* [Scheduling](schedule.hpp) uses a persistent pool. Only cheap load
  estimates run on the coordinator. Workers do the detailed probes and
  reuse private codec state. Restore order uses packet costs. Keep
  uniform jobs in input order. A failure propagates after the worker
  barrier so no incomplete group is written.
* [File stream](stream.hpp) performs one group of asynchronous read-ahead.
  Up to 80 MiB per group, 48 segments, maximum 4 MiB per packet. Cut on
  sustained statistical transitions within the original cell. Match whole
  segments against earlier unique segments in the same group, verify
  matches in full, store direct indices only, and materialize aliases after
  the independent workers join. No chain traversal. The file writer stages
  output on the destination volume and renames without replacement after
  the final check. A hard kill can leave a .part file in the test directory.
  No shell registration, installer, or change to the Gen2 format.

## Reproduction

Build with x64 MSVC 2022, Windows SDK, AddressSanitizer and the project
xxHash checkout. Use build.ps1. It only compiles the tools. The measurement
host is NL Desktop, Intel Core Ultra 7 265K, 20 logical processors. Stage
the executables in a fresh Transfer working folder. Run test.exe and
asan.exe with the installed FW3Ast.dll absolute path. The latter checks
the new C++ code, not the internals of the prebuilt DLL. Run roundtrip.ps1
with the ast3.exe path, Baseline folder and a new scratch directory.
Run measure.ps1 with Bin, Baseline and a new Out directory. Validation is
an optional directory containing hold-Fonts and hold-System32 assembled
by concatenating [manifest files](results/validation-files.csv) in row order
within each group. These exclude identical SHA-256s from earlier research
hold manifests. They are separate from the four development sets.
Stage additional-panels.ps1 with results/validation-files.csv beside it
on the desktop. Pass the bench.exe path and an existing empty output
directory. The additional panels depend on installed runtime and SDK
files. Compare the input digests with the recorded panels.txt.
Use summarize.py desktop-r38 9F for the current paired codec results. The
original baseline is available with summarize.py desktop-r6 03.

For manual single-file work use ast3.exe pack input.bin output.ag3 and
ast3.exe unpack output.ag3 restored.bin. No compression options are needed.
Files written by an experiment should be read with that same build.

## Measurement contract

The independent frame benchmark includes the full 20-byte packet header,
all model bytes, checksums and payloads. It leaves completed packets in
separate buffers, without file I/O or a final concatenation. Control 0
uses the installed Gen2 Duo through the same envelope, and raw storage
below 128 KiB. Policy 3 enables the R6 planner, engine and queue.
Policy 5 adds [cross-frame references](borrow.hpp). Up to 20 consecutive
unique packets share one reference domain. Packet results include every
reference descriptor. Policy 9 enables up to four source spans per
packet. Policy 15 (F) adds local sample selection and up to 16 spans.
All cross-frame policies depend on preceding packets in that domain
and cannot be used as independent lzbench block codecs.
The two common-wrapper times cannot be compared directly with lzbench
or installed app times. The separate file round trip includes grouping,
checksums, flushing, process startup and disk I/O.

Each width gets a fresh process with one warm-up per arm and four paired
measurements, alternating the first arm. Pin width one to CPU 0 and use
OS placement for twenty. Validate every restored byte outside the timer.
The peak working set includes the harness and both arms in the same
process. It cannot be used to infer per-codec peak memory. The summary
gives separate medians and also the median of paired percentage changes
in elapsed time. Negative means faster. Four pairs are exploratory.
Keep Silesia out of tuning and retain the frozen target.

## 2027-01-01 research checkpoint

The [initial i7-12700H runs](results/preliminary-12700H) predate the
desktop-only instruction. Do not mix them with the measurements below.
Unconditionally extracting duplicate pages on compressible input increased
the easy and medium totals by 2,382 and 1,270 bytes at first. Removing
bytes that Duo already encodes cheaply can change its match choices and
cost extra descriptors. Restrict page extraction to frames with evidence
of nonconstant adjacent replicas. Directly copy high-entropy gaps instead
of feeding them back through Duo. Retain the other path for structured gaps.

* [R4](results/desktop-r4-summary.csv) reduced the synthetic packet total
  from 161,511,722 to 88,277,452 bytes. No size wins on the four ordinary
  panels. The 4 MiB balanced 16-byte cycle gives 44 bytes including its
  seed and both integrity fields. The comparison packet is 4,194,337
  bytes including the common 20-byte header.
* [R5](results/desktop-r5-summary.csv) reused the digest from unmodified
  Gen2 literal packets. Consume the 13-byte prefix by shifting the header,
  verify the decoded bytes and the header with a combined check. The
  first restore used a loop of XXH3 streaming updates and ordinary copies.
  Random single-worker restore time rose 55.65% in that experiment.
* [R6](results/desktop-r6-summary.csv) streams aligned destination lines
  using AVX2 while computing the same XXH3 over input stripes. The 610 MB
  random panel now reduces paired encode and restore time by 30.28% and
  30.32% at one worker, 31.71% and 29.71% at twenty. All four pairs
  favor R6 for each of those cases. This measures the packet path with
  the common envelope and does not imply the installed app improved.
  Synthetic size falls 45.34%, but single-worker synthetic restore still
  costs 12.56% more. No compression size change on easy, medium, hard,
  fonts or system libraries. Easy parallel encode loses all four pairs
  (+3.96%). The next experiment should isolate the cost estimator and
  the 64 KiB prefix scan on heterogeneous queues. The ordinary file
  workloads still need a different way of exposing useful structure.

[R6 checks](results/desktop-r6/tests.txt) and the [sanitizer run](results/desktop-r6/asan.txt)
each checked 753 successful packet cases, 6,827 intentional rejections,
384 alignment/tail combinations, and worker recovery. The [file test](results/desktop-r6/round.txt)
checked 200,000,000 bytes from medium/0000.bin, an empty file and a
mixed file. The mixed file triggered one adaptive cut and reused
4,194,304 bytes from a nonadjacent segment. Seven corruptions rejected,
no partial output published, existing file preserved. These are bounded
tests. Neither comprehensive fuzzing nor crash durability was established.

## Cross-frame experiments R7–R11

The two desktop diagnostics [within](results/desktop-r7/audit.cpp) and
[between](results/desktop-r7/cross.cpp) use the R6 bench input helper.
Build with the Gen3 directory on the include path. Pass one development
directory per run. These are sampled matches with full byte extension,
not exact bounds. Unaligned counts refer to copy distances modulo 64.

| 610 MB set | Within frame ≥1 KiB | Unaligned subset | Earlier frames ≥2 KiB | Earlier frames ≥32 KiB |
|---|---:|---:|---:|---:|
| Easy | 69,938,273 | 67,123,362 | 36,774,524 | 6,307,880 |
| Medium | 15,043,924 | 12,157,310 | 37,426,592 | 20,826,623 |
| Hard | 5,382,944 | 4,105,056 | 12,011,400 | 6,813,874 |

* [R7](results/desktop-r7) tested a fixed plus drifting sample inside
  each frame. Within-frame deletion changes Duo's history. Dense mode
  saved 203,370 bytes on hard but cost 23.87% extra time on random
  and grew medium by 4,580 bytes. Reject. Arms 345, three rotations.
* [R8](results/desktop-r8) changed to one longest verified span from a
  previous frame. A prime-width stripe uses a different sampling slope
  per frame. The desk test used 1021 and 509 bytes. The dense variant
  saved 2,932,632 bytes on medium at +8.94% paired encode time.
* [R9](results/desktop-r9) moved the descriptor behind the compressed
  residual. This allows Duo to write directly into the destination.
  The dense 20-frame mode retained the savings. Shortening the search
  to five or ten frames (arms 6 and 7) surrendered savings with no
  observed speed benefit on medium. R8 and R9 used a fragment check.
  Use only the matching research build for these older test packets.
* [R10](results/desktop-r10-summary.csv) runs the search alongside the
  ordinary jobs. A group enters the scan with at least two eligible
  frames and at least one third eligible. The classifier looks for
  mixed binary structure. The scout publishes a monotonically increasing
  ready count. The residual decoder moves the shorter of its two gaps.
  Verify the entire original frame after the splice. This stronger
  check, combined with per-group serial completion, left the medium
  20-worker restore 15.17% slower by paired median.
* R11 retains the complete check. Each reference points strictly
  backwards inside one group. The worker completing the second of the
  residual and its source performs the splice and verification. Only
  a verified result may notify descendants. The chain depth is bounded
  by the cohort. Exceptions propagate at the worker barrier.

For reproduction from the R75 sources, work on a copy of the lab outside
the repository with LF line endings. Use `git -c core.autocrlf=false apply -R`
with [R74 to R75](results/desktop-r74/to-r75.patch),
[R73 to R74](results/desktop-r73/to-r74.patch),
[R72 to R73](results/desktop-r72/to-r73.patch),
[R71 to R72](results/desktop-r71/to-r72.patch),
[R70 to R71](results/desktop-r70/to-r71.patch),
[R69 to R70](results/desktop-r69/to-r70.patch),
[R68 to R69](results/desktop-r68/to-r69.patch),
[R67 to R68](results/desktop-r67/to-r68.patch),
[R66 to R67](results/desktop-r66/to-r67.patch),
[R65 to R66](results/desktop-r65/to-r66.patch),
[R64 to R65](results/desktop-r64/to-r65.patch),
[R63 to R64](results/desktop-r63/to-r64.patch),
[R62 to R63](results/desktop-r62/to-r63.patch),
[R61 to R62](results/desktop-r61/to-r62.patch),
[R60 to R61](results/desktop-r60/to-r61.patch),
[R59 to R60](results/desktop-r59/to-r60.patch),
[R58 to R59](results/desktop-r58/to-r59.patch),
[R57 to R58](results/desktop-r57/to-r58.patch),
[R56 to R57](results/desktop-r56/to-r57.patch),
[R55 to R56](results/desktop-r55/to-r56.patch),
[R54 to R55](results/desktop-r54/to-r55.patch),
[R53 to R54](results/desktop-r53/to-r54.patch),
[R52 to R53](results/desktop-r52/to-r53.patch),
[R51 to R52](results/desktop-r51/to-r52.patch),
[R50 to R51](results/desktop-r50/to-r51.patch),
[R49 to R50](results/desktop-r49/to-r50.patch),
[R48 to R49](results/desktop-r48/to-r49.patch),
[R47 to R48](results/desktop-r47/to-r48.patch),
[R46 to R47](results/desktop-r46/to-r47.patch),
[R45 to R46](results/desktop-r45/to-r46.patch),
[R44 to R45](results/desktop-r44/to-r45.patch),
[R43 to R44](results/desktop-r43/to-r44.patch),
[R42 to R43](results/desktop-r42/to-r43.patch),
[R41 to R42](results/desktop-r41/to-r42.patch),
[R40 to R41](results/desktop-r40/to-r41.patch),
[R39 to R40](results/desktop-r39/to-r40.patch),
[R38 to R39](results/desktop-r38/to-r39.patch),
[R37 to R38](results/desktop-r37/to-r38.patch),
[R36 to R37](results/desktop-r36/to-r37.patch),
[R35 to R36](results/desktop-r35/to-r36.patch),
[R34 to R35](results/desktop-r34/to-r35.patch),
[R33 to R34](results/desktop-r33/to-r34.patch),
[R32 to R33](results/desktop-r32/to-r33.patch),
[R31 to R32](results/desktop-r31/to-r32.patch),
[R30 to R31](results/desktop-r30/to-r31.patch),
[R29 to R30](results/desktop-r29/to-r30.patch),
[R28 to R29](results/desktop-r28/to-r29.patch),
[R27 to R28](results/desktop-r27/to-r28.patch),
[R26 to R27](results/desktop-r26/to-r27.patch),
[R25 to R26](results/desktop-r25/to-r26.patch),
[R24 to R25](results/desktop-r24/to-r25.patch),
[R23 to R24](results/desktop-r23/to-r24.patch),
[R22 to R23](results/desktop-r22/to-r23.patch),
[R21 to R22](results/desktop-r21/to-r22.patch),
[R20 to R21](results/desktop-r20/to-r21.patch),
[R19 to R20](results/desktop-r19/to-r20.patch),
[R18 to R19](results/desktop-r18/to-r19.patch),
[R17 final to R18](results/desktop-r17-final/to-r18.patch),
[R17 checks](results/desktop-r17/to-final.patch),
[R16 to R17](results/desktop-r16/to-r17.patch),
[R15 to R16](results/desktop-r15/to-r16.patch),
[R14 to R15](results/desktop-r14/to-r15.patch),
[R13 to R14](results/desktop-r13/to-r14.patch),
[R12 to R13](results/desktop-r12/to-r13.patch),
[R11 to R12](results/desktop-r11/to-r12.patch),
[R10 to R11](results/desktop-r10/to-r11.patch), then
[R6 to R10](results/desktop-r6/to-r10.patch). This was verified against
the original R6 files. R7, R8 and R9 have separate forward patches
against R6 in their result directories. R7 uses arms 345, R8 uses 345
and R9 uses 3567. The research app remains a single-file experiment.

[R11 packet measurements](results/desktop-r11-summary.csv) compare four
rotated pairs, after warm-up, with the same build running policy 3.
On medium the 40 references saved 2,932,632 bytes. At 20 workers paired
median elapsed time increased by 7.08% for compression and 5.93% for
restoration. Easy grew 198 bytes. Neither holdout improved in size.
System32 paid 10.88% extra parallel compression time with no size win.
Do not generalize the medium result to new inputs. Extra screening is
needed before enabling the path broadly. No Silesia tuning or rerun.
[Tests](results/desktop-r11/tests.txt) and [ASan](results/desktop-r11/asan.txt)
exercise the 1, 2, 7 and 20 worker paths. Forty linked cases with
recomputed outer checksums were rejected in each build.

## Single-file experiments

R12 recycles two input buffers and one restored buffer, combining
per-group length writes. [R12 trials](results/desktop-r12-summary.csv)
show 5.23% and 3.32% lower paired median time than R11 on the 610 MB
medium stream. R13 overlaps writing the previous batch with work on
the current batch. One writer owns the destination at a time. Both
buffers outlive their outstanding asynchronous operations. This costs
an additional set of packet buffers or a second restored group.

[R13 file results](results/desktop-r13-summary.csv) on NL Desktop,
Core Ultra 7 265K, C drive, 990 PRO 1 TB. Run stream-check.ps1 with
R6, preceding candidate, current candidate, the 02-medium directory,
a new empty working directory and -Profile. The parameter names R11 and
R12 identify the two slots originally used in R12. For R13 pass R12 and
R13 there. Run file_summary.py to summarize the captured file records.
The 610 MB file concatenates 1,000 inputs. The 200 MB case is the first
of those inputs. Each process opens a file, performs its job, flushes and
exits. One warm-up per arm. Alternate four pairs with Windows caching
active. Compare all restored bytes with fc /b after timing and verify
the source hash. Check the two candidates produce identical archives
for 610 MB. No production directory metadata or small file I/O measured.

| 610 MB input | Bytes | Pack ms | Unpack ms |
|---|---:|---:|---:|
| R6 | 229,746,287 | 311.093 | 454.154 |
| R13 | 226,857,889 | 273.617 | 382.563 |

All four pairs favor R13 on both elapsed times. Paired median changes
are −11.78% and −15.76%. Separate timing medians above are calculated
before rounding. The 200 MB case saved 3.15% in bytes. Restoration
won only two of four pairs there. In a separate [memory sample](results/desktop-r13/working-set.txt)
the peak working set observed at 5 ms intervals increased from 333 to
450 MiB for encode and 147 to 228 MiB for decode. The last few ms may
be missed. The 610 MB file truncated halfway through decoding was
[rejected](results/desktop-r13/truncated.txt) with no partial file.

[I/O-matched control](results/desktop-r13/no-links.txt) uses file-pairs.ps1
with R13 rebuilt with Islands in place of Dense in pack() as arm 0
and the normal R13 as arm 1. Same 610 MB source hash. Archive size
without links reverted to R6. Times without and with links respectively
were 269.307 and 276.430 ms packing, 392.047 and 388.988 ms unpacking.
The paired median cost of linking was +1.93% and −0.96%. The major
speed improvement comes from stream scheduling. No product promotion.
Next investigate avoiding scans for groups without reusable spans and
reducing live packet allocation without stalling the writer.

## Reusing buffers and changing the write path

* R14 compacts one side of a match in the file reader's private copy.
  Preserve the original digest first and wait for the last possible
  reader in the search cohort. Immutable memory inputs still use scratch.
  Sharing one restore buffer across writes saved 80 MiB on medium but
  waiting for complete writes cost 3.59% in paired restore time.
* R15 publishes each packet after the write call returns. On restore
  the writer publishes its consumed prefix in 8 MiB increments. Workers
  wait only until their own ranges are available. Aliases wait for the
  writer to finish. On failure the writer releases waiters and rethrows
  through its future before publication. Medium restore saved 8.20% and
  random saved 11.69% relative to R13. Medium packing cost 3.06%.
* R16 alternates four late packet slots between two banks. The packing
  penalty measured against R13 narrowed to 1.05% on medium. A separate
  [200 MB trace](results/desktop-r16/stages) on the desktop showed about
  20 and 49 ms in final flush and rename for pack and unpack respectively.
  It is one diagnostic run and excludes startup and shutdown.
* R17 changes only file staging and write alignment. With a source of
  at least 4 MiB, a fixed NTFS target and a logical sector size dividing
  4096, open the new temporary output with FILE_FLAG_NO_BUFFERING.
  Coalesce archive fragments in aligned 4 MiB storage. Submit aligned
  decoded spans directly. Zero-pad the last partial sector, truncate to
  the logical byte count, verify the file length and flush before rename.
  See the Windows [buffering requirements](https://learn.microsoft.com/en-us/windows/win32/fileio/file-buffering).
  The tested desktop has 512-byte logical and 4096-byte physical sectors.
  Other storage topologies and sustained writes after cache exhaustion
  are unverified. This experiment does not change the installed app.

Run [io-pairs](io-pairs.cpp) with the R13 executable, candidate executable,
one 1,000-file panel directory and an unused scratch directory on the same
volume. Each arm runs as a separate process. The clock includes process
startup, staging, flush, rename and exit. Capture peak working set while
waiting at 2 ms intervals. Very short final peaks can be missed. Emit
a row only after checking all restored bytes and all archive bytes against
the first control archive. No file cache purge. Run [io_summary.py](io_summary.py)
on the collected results. The median of paired changes is computed from
four rotations without the initial warm-up. Earlier R17 timing used the
R16 in-memory test binary. The final pass rebuilds every binary with the
current headers and adds direct-output boundary tests.

### R17 desktop result

The [summary](results/desktop-r17-summary.csv) includes intermediate
screens and the final four sets. For each set the file contains the
concatenated bytes of the 1,000 originals. Both arms used the same C
volume, installed Duo backend and buffered input. Direct output can
affect the following unpack's cache state. The benchmark represents
pack followed by unpack on this desktop. It does not isolate the codec
or measure creation of thousands of directory entries.

| 610 MB file | R13 → R17 pack ms | R13 → R17 unpack ms | Peak pack MiB | Peak unpack MiB |
|---|---:|---:|---:|---:|
| Easy | 191.1 → 173.5 | 380.0 → 158.7 | 238.7 → 231.0 | 201.0 → 121.1 |
| Medium | 295.1 → 233.0 | 416.9 → 212.9 | 450.7 → 350.4 | 228.7 → 148.6 |
| Hard | 371.4 → 227.4 | 403.3 → 265.2 | 402.4 → 327.4 | 285.6 → 205.7 |
| Random | 367.7 → 221.8 | 396.4 → 274.9 | 352.4 → 291.9 | 269.6 → 189.4 |

All 16 measured pairs favored R17 for both operations, with identical
archives. This iteration changes file latency and memory usage. It
does not advance the Silesia in-memory compression ratio target.
See [release checks](results/desktop-r17-final/tests.txt),
[ASan](results/desktop-r17-final/asan.txt) and
[file checks](results/desktop-r17-final/round.txt). AddressSanitizer
covers the lab checks including delayed and failing sinks. It does
not instrument the installed Duo DLL or the separate file executable.
The executable digests checked on the desktop were
`B74E20FDDAE1F8ECA6614AC00B18E90AEB4C339D85603317D70F912C734F0D59`
(R13) and `2B11C0BF499EBA85D1ED2A7A0CB1F5A2888B19DEC01A419FE0B14351DEEB299A`
(R17). The next priority for the codec itself remains the cost of
searching groups with no cross-frame matches.

## R18 through R22, disjoint references and parallel input

The [R18 map](results/desktop-r18/diagnostic) attributes 2,836,268 of
2,932,632 bytes saved at stride 509 on medium to three of eight cohorts.
Compile map.cpp with the R17 final include path and run with DLL and
panel paths. The [R19 hit survey](results/desktop-r19/diagnostic) uses
the R18 include path and takes just the panel path. It counts potential
copies. Only a full encode measures how many bytes these copies save.

* R18 stopped after an unproductive first third and raised the structured
  fraction required to start a scan. Alone this cost 96,364 bytes on
  medium. Checking for a matching eight-byte word on either side at a
  distance of 32,760 before spending an extension attempt saved 265,476
  bytes relative to R17 at stride 509 and 294,656 at stride 383.
  [Four rotations](results/desktop-r18/02-medium-20.csv) used arms 5678.
* R19 retained up to four disjoint matches of at least 16 KiB each.
  Require 64 KiB total and leave at least 128 KiB for Duo. The probe
  distance for these smaller matches is 8,184. In the [five rotations](
  results/desktop-r19/02-medium-20.csv) with arms 56789, medium fell
  by 1,640,168, 2,203,904 and 2,543,182 bytes for strides 509, 383 and
  263 respectively. Arm 7 retained the single-reference witness.
  Select arm 9 at stride 263 before evaluating the additional panels.
* R20 keeps the largest gap in place on disposable inputs, moves the
  neighboring gaps and sends the contiguous remainder to Duo. For
  immutable inputs the worker uses private scratch. A Bundle packet
  includes the 20-byte common header, Duo payload, original 64-bit
  digest, 32-bit count and 16 bytes per reference. The reader validates
  offsets and lengths before scheduling. Each source interval and the
  residual contribute one completion. The last one reconstructs and
  checks the original before releasing its dependents. Backward edges
  stay inside the 20-job cohort. The old Linked packet still represents
  a single span. R17 cannot read Bundle packets. Keep .ag3 experimental.

### Codec validation

The [R20 summary](results/desktop-r20-summary.csv) compares policies
5 and 9 on the same desktop in the same executable. Medium fell from
226,760,841 to 224,217,659 bytes with 11 single and 30 multiple references.
One worker packed in 1,092.729 vs 1,086.842 ms and unpacked in 402.338 vs
405.600 ms. At 20 workers, pack changed from 86.705 to 85.585 ms and
restore from 38.767 to 39.501 ms. Easy saved 198 bytes. Hard and random
had identical sizes across arms. Fonts showed a regression at 20 workers
of 7.91% and 10.10% paired time with no size gain. System32 was flat
in size. On the [additional panels](results/desktop-r20/panels.txt),
463 runtime DLLs grew by 14,379 bytes with 7.73% faster paired packing
and 2,470 SDK headers showed unchanged size and 0.46% longer packing.
The extra inputs exclude exact digest duplicates of the validation
manifest and one another. Overlap with development content is unknown.
The synthetic data and these samples do not establish a Silesia win.

### Standalone file validation

Reproduce with `io-pairs.exe control.exe ast3.exe panel new-folder --per-arm`
for R17 vs R20 or R22. Omit the last flag when comparing R20 with R21
or R22 to enforce identical archives across both arms. Every restore is
byte-compared with the source and every timed archive with its reference.
Run `python io_summary.py r22` for the [paired results](results/desktop-r22-summary.csv).
The 1,000 inputs per panel are joined into a single 610,000,000-byte file.
Input uses the filesystem cache. Each trial includes launch, file I/O,
output flush and publish. The table uses four timed medians per arm after
warm-up. Percentages in the linked CSV are medians of paired differences.

* [R20](results/desktop-r20/file.txt) saved 2,587,416 bytes on medium
  at a cost of 2.23% pack and 2.55% unpack time vs R17.
* [R21](results/desktop-r21/02-medium.csv) moved search into read-ahead.
  It saved 3.7 MiB of peak working set and increased paired pack time by
  1.36% vs R20. Revert that change.
* [R22](results/desktop-r22/screen) splits pack input reads of 16 MiB or
  more into four disjoint ranges on the same handle. Each has a private
  event and an explicit 64-bit offset. Join the outstanding operations
  before reusing memory. The R20 packet bytes were identical on medium
  and random. Paired pack times fell 4.98% and 6.88% respectively.
  The unpack reader is unchanged from R20.

| Panel | R17 → R22 bytes | Pack ms | Unpack ms | Peak pack MiB |
|---|---:|---:|---:|---:|
| Easy | 51,021,602 → 51,020,673 | 173.45 → 119.14 | 161.97 → 161.38 | 231.3 → 232.5 |
| Medium | 226,857,889 → 224,270,473 | 231.86 → 218.51 | 212.09 → 214.59 | 349.8 → 352.5 |
| Hard | 592,731,707 → 592,731,707 | 228.81 → 224.51 | 261.59 → 270.70 | 327.6 → 328.7 |
| Random | 610,003,624 → 610,003,624 | 220.26 → 207.33 | 271.13 → 274.28 | 291.9 → 294.9 |

R22 won 15 of 16 pack pairs. Restore showed no consistent gain.
The medium single-file subset of 200 MB fell to 68,501,912 bytes.
The next question is how much restore time is spent waiting for output
versus resolving dependencies. Measure those separately before changing
the decoder. Cached source reads and unbuffered mixed device measurements
are different workloads.

See [release tests](results/desktop-r22/tests.txt),
[ASan](results/desktop-r22/asan.txt), [CLI tests](results/desktop-r22/round.txt)
and [read-check.exe](results/desktop-r22/reader.txt). The last test runs
in a writable NTFS scratch folder and uses a temporary sparse file to
check 16 MiB ± 1 across 4 GiB, parallel EOF and reuse. The ASan run
covers check.cpp only. The checked desktop executable digests were
`EB55AC0707FA23321F968DCA082074164E59A63A165E10964A459B65E77FC18E`
(R20), `D663ACCC3868740BC288A8F9128B991A6956F3BABBD304B602121F8FAF2796D5`
(R22 screen) and `D06D56CF5FF94D4E22788BCDBBF7ED937DC5B396BFBE3EE0484DEEA6E8A199D8`
(R22 final). Reverse patch restoration was checked through R6.

## R23 through R25, file restore

### Measuring reader, worker and writer overlap

The first trace build used an unmodified source path. Its [same-executable
pairs](results/desktop-r23/noise) provide a noise check. Medium restore
varied 2.48% and easy pack 3.02% in paired medians even with identical
binaries. Avoid interpreting changes of a few percent in isolation.

Generate instruments with [trace-gen.py](results/desktop-r23/diagnostic/trace-gen.py)
using the R22 or R25 source folder and a new work directory as arguments.
Build main.cpp and io-pairs.cpp from the generated directory with the
usual release flags. In an empty working directory on NL Desktop run
`io-pairs.exe ast3.exe ast3.exe panel scratch` once per panel. The
instrumented harness runs the same executable three times, verifying
the restored bytes and archive consistency. Rename groups.csv and
write.csv to PANEL-g.csv and PANEL-w.csv between panels, e.g.
02-medium-g.csv and 02-medium-w.csv. Pass their directory to
[trace-summary.py](results/desktop-r23/diagnostic/trace-summary.py).
The trace is limited to 64 groups per file and uses the median of all
three runs. Use the uninstrumented pairs for timing claims.

Read covers group metadata, payload input, allocation and header checks.
Decode phase includes waiting for output buffer reuse. Join is further
time spent waiting once decode has finished. Writer idle sums gaps between
consecutive writes of whole groups. Active includes the final tail.
Writer times overlap the reader and workers. Gate, decode and finish
thread-ms sum worker durations. Finish includes reference completion,
copy and hash verification. These totals cannot be added to wall times.

For [R22](results/desktop-r23/profile.txt), median random read and setup
occupied 203.39 ms within 244.54 ms from CLI argument processing to output
publication. The writer had 65.99 ms of gaps between groups. Medium used
87.71 ms for input and 13.60 thread-ms for reference completion across
41 linked packets. Easy spent 24.68 ms in input and 113.58 ms in output.
This led to changing input before changing dependency scheduling.

### Reader experiments

* [R23](results/desktop-r23) validates the group table and prepares all
  destination spans before reading. Four buffered ranges in parallel
  reduced paired random restore time 18.83% vs R22. Medium improved
  2.40% with two wins in four pairs. Peak working set grew about 3 MiB.
* [R24](results/desktop-r24) tried four ranges with unbuffered reads
  on fixed NTFS volumes for archives at least 4 MiB and lowered the
  internal split threshold from 16 to 4 MiB. Paired restore fell 3.52%,
  2.62% and 4.46% on easy, medium and random vs R23. These runs change
  both factors and cannot attribute the difference to either alone.
* R25 submits up to eight overlapped reads directly into the packet
  storage. Each slot owns its event and OVERLAPPED until completion.
  Align the physical request outward to 4 KiB and expose only the exact
  logical subspan. A partial last sector must cover every requested
  payload byte. Drain all pending requests on error before freeing memory.
  Metadata uses a separate two-page window. Small or nonqualifying files
  retain buffered input. The writer and the codec format are unchanged.

### R25 validation against R22

Use `io-pairs.exe R22.exe ast3.exe panel new-folder` without --per-arm.
Each process packs or restores one file on C. The source is the joined
610 MB panel. Verify each restore and each archive byte for byte. One
warm-up and four paired trials per arm, alternating the first arm. Run
`python restore_summary.py` for the [summary](results/desktop-r25-summary.csv).
Times are independent medians. The paired percentage is the median of
the four within-pair changes.

| Panel | Pack ms | Unpack ms | Paired unpack | Wins | Peak unpack MiB |
|---|---:|---:|---:|---:|---:|
| Easy | 123.20 → 123.16 | 159.37 → 158.95 | −0.33% | 2/4 | 121.04 → 121.28 |
| Medium | 220.55 → 220.28 | 206.01 → 199.24 | −2.53% | 4/4 | 148.56 → 148.70 |
| Hard | 218.51 → 216.24 | 256.31 → 225.31 | −11.88% | 4/4 | 205.71 → 205.97 |
| Random | 206.67 → 209.81 | 264.17 → 227.13 | −13.09% | 4/4 | 189.50 → 189.71 |

The [R25 trace](results/desktop-r25/profile.txt) shows hard and random
read times of 151.67 and 157.58 ms, down from 192.36 and 203.39 ms.
Gaps between output groups narrowed from 56.97 to 18.95 ms and 65.99
to 23.21 ms. Medium read time fell from 87.71 to 58.27 ms while gate
waits rose from 274 to 420 thread-ms. On easy, the writer was active
for 109 ms out of 134 ms. The small medium timing gain is comparable
to the same-binary noise estimate. These measurements compare the full
reader changes against R22. They do not isolate the effect of queue
depth eight against R24. The next scheduling experiment should focus
on output reuse for compressible data without adding a second 80 MiB
buffer. Silesia and installed Gen2 results remain separate.

[Release](results/desktop-r25/tests.txt) and [ASan](results/desktop-r25/asan.txt)
exercise the engine and scheduling. Run read-check.exe and read-asan.exe
in a scratch NTFS directory with the ASan runtime on PATH. The
[reader](results/desktop-r25/reader.txt) and [reader ASan](results/desktop-r25/reader-asan.txt)
checks include 4 GiB crossing, unaligned metadata, one missing payload
byte, invalid buffer capacity with reads outstanding and reuse on error.
The [CLI checks](results/desktop-r25/round.txt) cover tails, aliases,
truncation, corruption and overwrite protection. The standalone CLI
and installed DLL are outside ASan coverage. The checked desktop hashes
are `78CFCE67690C2A8AE2B176300985F3AF03E7CCAFADDFD7637C8B3441EC3BEF3A`
(R23), `71788FCF93FB6AAF6FCE8B3B906E3691719ADE7406BE87110105CAB0D72F6A96`
(R24) and `843B3B57CA06DEEF6316F34E6343C270D80AAF091D99F2155714CB6C3C465A28`
(R25). Reverse patches were checked against every snapshot back to R6.

## R26 through R28, output reuse

* [R26](results/desktop-r26) submitted 1 MiB writes with up to eight
  outstanding requests, publishing the completed prefix in order.
  Easy and medium restore slowed 15.70% and 12.97% vs R25. The trace
  counted 562 calls in each run, zero immediate successes and zero
  outstanding earlier group writes observed at the next submission.
  WriteFile itself consumed a median 140.73 ms on easy. A pending
  return code did not guarantee useful overlap. [R27](results/desktop-r27)
  extended EOF by one validated group at a time before submission.
  Median time inside WriteFile fell to 123.10 ms on easy, still with
  no outstanding earlier requests observed. Both variants were removed.
  To reproduce these traces use the respective trace-gen.py on a
  restored source snapshot and the R23 trace instructions. In calls.csv
  the fields are calls, immediate completions, prior outstanding sum
  and elapsed submission ms. R26 used literal backslash-n delimiters.
* [R28](results/desktop-r28) retained the synchronous R25 writer. For
  full groups with less than half the raw bytes on wire, alternate the
  last 8 MiB between two locations when a packet boundary permits it.
  The writer captures its own tail by value. The next group can reuse
  the other location immediately. Wait for the writer before placing
  any aliases. On easy and medium, paired restore fell 4.62% and 5.01%
  (eight wins in eight pairs), at about 8 MiB more peak working set.

## R29 through R38, sample alignment and match budgets

Two exact copies can be shifted by an arbitrary number of bytes. Each
sample now chooses a location inside a short window using the smallest
byte after XOR with 0xA5, resolving ties to the left. Nearby samples of
the same content can thus converge on the same byte. This ranks samples
only. Every stored match still requires exact comparison. Recorded
positions are relative to their parent, independent of thread order.

* R29 used 16-byte windows at strides 383, 509 and 769 (arms A, B and C).
  Medium grew by 1.82, 1.71 and 0.24 MB vs policy 9. R30 spread adjacent
  lanes' sampling slopes apart using a fixed-point golden-ratio multiplier.
  At stride 769 this saved 40,154 bytes vs policy 9. The [per-frame survey](results/desktop-r30/diagnostic)
  found that 39, 31 and 14 frames hit the 128 extension limit, compared
  with none at policy 9. R31 checked three interior witness words before
  extension, reducing those counts to 36, 27 and 7, [measured here](results/desktop-r31/diagnostic).
  Put the diagnostic probe.cpp and its instrumented borrow.hpp beside
  the matching snapshot's bench.cpp and other headers. Build probe.cpp
  as bench.cpp and pass the DLL path and medium panel directory.
* R32 replaced the extension count with 512 KiB of unproductive work
  per frame, charging the compared length plus 64 per failed extension.
  Keep populating the dictionary after reaching that budget. At stride
  383 medium fell from 224,217,659 to 223,304,707 bytes. R33 let the new
  policies retain eight matches. Another 223,413 bytes came off at that
  stride. R34 returned to four spans to isolate 32-byte sample windows.
  Stride 509 gave 223,261,947 bytes. R35 capped total extension work
  at twice the frame size, checked before each extension.
* [R35 memory](results/desktop-r35-summary.csv) confirmed the size saving
  but paired medium pack time increased 2.25% at 20 threads. In
  [R35 file pairs](results/desktop-r35-progress.csv), medium fell from
  224,270,473 to 223,314,761 bytes, costing 4.42% pack time and reducing
  restore time by 2.43%. On random both arms slowed abruptly after two
  trials. See the [individual rows](results/desktop-r35/files/04-random.csv).
  Avoid interpreting that series as stable absolute throughput.
* R36 tested a 16-span limit with minimum matches of 16, 8 and 4 KiB
  (D, E and F). Require four times that minimum in total and leave at
  least 128 KiB for the general codec. Against R25's policy 9 the medium
  totals were 223,060,103, 222,693,875 and 222,143,549 bytes. R37 put the
  five-bit sample displacement into the dictionary slot. It shortens the
  lookup tag, so verify the entire seed after every candidate hit.
  Compare 32 bytes per step in both directions, using leading and trailing
  bit counts on mismatch masks. All five medium packet digests matched
  R36. Arm F paired pack overhead was 2.77% in R36 and 0.52% in R37
  relative to concurrent controls. The two screens ran at different
  times. This alone does not establish the size of the speedup.

R38 selects arm F for the standalone lab path. R35 and earlier readers
may reject these shorter matches or larger bundles. Keep the .ag3
experiment separate from .ast. For R29–R34 run bench.exe with DLL,
panel, thread count, four rotations and 9ABC. R35 uses four with 9B,
R36 and R37 use five with 9BDEF, R38 uses four with 9F. For R26 and
R28 use io-pairs.exe with R25 and require identical archives. For R35
and R38 use R25 and --per-arm to check each encoder against its own
warmup. The inputs, uncompressed output and archive stability are
checked independently of the measured times.

### R38 validation

See [R38 memory](results/desktop-r38-summary.csv). Both arms use the
same current executable with the installed Duo DLL. Policy 9 matches
the previous codec's frame digest and compressed byte count on all
18 panel and width combinations. The medium 610 MB panel fell by
2,074,110 bytes, or 0.93%, with 49 multi-reference packets. Every
single-worker and parallel packet digest agreed within each policy.

| Medium | R25 → R38 encode ms | R25 → R38 restore ms | Paired encode | Paired restore |
|---|---:|---:|---:|---:|
| 1 worker | 1077.845 → 1078.892 | 402.304 → 403.659 | +0.45% | −0.06% |
| 20 workers | 84.483 → 84.196 | 37.577 → 38.395 | −0.58% | +1.99% |

The [additional inputs](results/desktop-r38/panels.txt) retain the same
SHA-256 as R20. Runtime DLLs fell from 85,324,543 to 85,107,354 bytes
with 16 multi-reference packets. At 20 workers this cost 6.92% pack and
3.51% unpack time. Both operations lost all four pairs. At one worker
the penalties were 2.42% and 5.69%. Fonts took 6.86% longer to pack
at 20 workers with zero references. Other panel sizes were unchanged.
The executable's peak working set in these in-memory runs includes the
input, both arms and the test harness. It cannot isolate a per-arm
memory difference. The standalone file results measure child peaks
independently.

The [release](results/desktop-r38/tests.txt) and [ASan](results/desktop-r38/asan.txt)
tests include 4,096 scalar/SIMD comparisons, all 16 descriptor positions,
48 restores with multiple edges and dependent parents and 264 malformed
extended packets with recomputed checksums. The delayed sink test covers
four full groups, two alias placements in alternating tails, a failure
at write 20 and reuse of the worker pool. The [file checks](results/desktop-r38/round.txt)
include failed publication, truncation, direct-I/O boundaries, repeated
data and a 200 MB medium subset. The subset is 66,852,867 bytes in R38,
down from 68,501,912 in R25. Do not treat that subset as an independent
validation corpus or its one-off time as a paired speed measurement.

See [progress_summary.py](progress_summary.py) and the [complete paired
file and codec series](results/desktop-r38-progress.csv). In these file
tests, each 610 MB panel is joined as one file on the same 990 PRO.
Both arms include full launch, read, processing, output flush and rename.

| R25 → R38 | Bytes | Pack ms | Unpack ms | Peak unpack MiB |
|---|---:|---:|---:|---:|
| Easy | 51,020,673 → 51,020,673 | 123.38 → 123.95 | 161.97 → 152.68 | 121.32 → 129.26 |
| Medium | 224,270,473 → 222,060,938 | 215.01 → 234.39 | 201.29 → 194.38 | 148.76 → 156.56 |
| Hard | 592,731,707 → 592,731,707 | 215.99 → 217.43 | 227.08 → 230.88 | 205.96 → 205.96 |
| Random | 610,003,624 → 610,003,624 | 207.84 → 210.57 | 221.64 → 222.97 | 189.57 → 189.63 |

Medium lost all four file pack pairs at +9.41% paired time despite a
roughly neutral in-memory result. Restore won all four at −2.93%.
The standalone R38 digest verified on both desktop deployments was
`3AF290BDC59A23DA6A39F8D998AC7ED4B31EB1745970B758F7B0A7CEEA1014ED`.
All reverse patches from R38 through R6 were checked against the
corresponding source snapshots. Keep R25 available for speed comparisons.

## R39 through R41, scheduling search before compression

The R38 medium penalty appeared in the standalone file path. Its
disposable inputs cannot be compacted until the last potential reader
finishes. Reuse the same R38 frame format and compare exact archives
while changing when that work runs.

* [R39](results/desktop-r39/02-medium.csv) compacted into private scratch
  when later probes were still reading the input. Pack time rose 3.37%
  and peak working set rose from 354 to 429 MiB. Avoid the extra copies.
* [R40](results/desktop-r40/02-medium.csv) computed landmarks across the
  worker pool first. A 32-bit word stored the bucket, tag and displacement.
  The serial pass could often avoid fetching the source until a hit.
  Standalone pack fell 2.17% in three of four pairs at about 1.6 MiB
  more memory. The [in-memory screen](results/desktop-r40/memory)
  still cost 1.73% pack time vs policy 9 on medium. Drop the extra
  dispatch barrier and sample array.
* [R41](results/desktop-r41/02-medium.csv) revisited R21 after the
  R22 split reader and R38 search changed relative costs. Prepare the
  next group's boundaries and complete reference search in the input
  task while the existing worker pool compresses the current group.
  Separate input metadata from output buffer ownership. Wait for the
  input task before publishing its plans, preserve the writer's release
  fence for packet storage and skip a second search. The first group
  retains normal pool scheduling. Against R38, pack fell 3.16% in four
  of four pairs, with 2.78 MiB less peak working set. All 222,060,938
  archive bytes matched R38 on every run.

For the three intermediate screens, run io-pairs.exe with R38, the
candidate, medium panel and a fresh folder. For the final comparison
use R25 and R41 with --per-arm for each of the four panels. The R41
change is confined to the file path. Use the R38 arm 9 vs F series
for in-memory codec performance. The standalone executable digests
were `D314FB0C41DDA9169E264CD87D00578BD7CE2CB1F0FE94211EAD129BF338E8B8`
(R41 screen) and `0AE5932389A68DE4F978A205C5D930B99DE2738CCDB631C298026168B50293A0`
(R41 rebuilt with the test suite). Reverse patch verification passed
against each snapshot through R6.

### R41 file results

[Raw data](results/desktop-r41/final), [paired summary](results/desktop-r41-summary.csv)
and [reproduction script](results/desktop-r41/summarize-files.py).
Each row uses four pairs on C after one warm-up per executable.
Percentages in the CSV are medians of within-pair changes. All restored
bytes and the stability of each build's archive were checked. Archive
sizes agree with R38 on every panel. Only the independent medium
R38 vs R41 screen directly checked cross-build archive bytes.

| R25 → R41 | Bytes | Pack ms | Unpack ms | Peak unpack MiB |
|---|---:|---:|---:|---:|
| Easy | 51,020,673 → 51,020,673 | 125.93 → 120.39 | 158.51 → 152.91 | 121.22 → 129.27 |
| Medium | 224,270,473 → 222,060,938 | 217.06 → 224.42 | 202.38 → 195.56 | 148.73 → 156.56 |
| Hard | 592,731,707 → 592,731,707 | 220.78 → 218.24 | 224.54 → 227.89 | 205.90 → 205.95 |
| Random | 610,003,624 → 610,003,624 | 216.11 → 206.52 | 223.76 → 223.78 | 189.59 → 189.68 |

Medium traded 3.40% paired pack time for 2,209,535 fewer bytes and
3.88% less paired restore time. All four medium pack comparisons
favored R25. Hard restore favored R25 in all four at a 1.09% median
difference. Keep the result experimental. The next question is whether
the scanner can reject low-value references before spending the full
compaction, hashing and dependency cost. Evaluate new routing rules
on fresh validation data. The original Silesia target remains open.

[Release](results/desktop-r41/final/tests.txt), [ASan](results/desktop-r41/final/asan.txt),
[reader ASan](results/desktop-r41/final/reader-asan.txt) and
[file checks](results/desktop-r41/final/round.txt) passed on the desktop.

## R42 through R46, what does a reference buy?

The [R41 worker experiment](results/desktop-r42/diagnostic/yield41.cpp)
recreated the file planner's 53 linked medium frames, including adaptive
cuts. For each frame it compared a link against independent encoding
on logical processor 0 with a hot private copy, alternating order over
four pairs after warm-up. Each reconstruction passed a byte comparison.
Scout time, dependencies between workers, I/O and process launch are
outside the timings. The [per-frame table](results/desktop-r42/diagnostic/yield-table.csv)
accounts for 7,685,349 saved packet bytes. Summed rounded median changes
were about −29.3 worker-ms packing and −1.09 worker-ms restoring.
Eight links slowed both operations while saving 250,400 bytes together.
One frame grew by 126 bytes. The five links omitting under 64 KiB
saved only 70,319 bytes and cost 989 and 855 worker-µs respectively.
In a separate [counter run](results/desktop-r42/diagnostic/counts.csv)
467 of 11,725 extensions in the first two groups reached 4 KiB.

To reproduce, compile yield41.cpp with the R41 headers and bench.cpp
on the include path using the bench flags. Pass the Duo DLL and medium
directory. Feed the CSV to recover-yield.py. Run stages.py with the R41
folder and a new scratch folder, then build probe.cpp against the latter
and pass the medium directory. For [R46 scan timings](results/desktop-r46/diagnostic)
build scout-time.cpp against R46 and pass the same directory. Run
scout-time.py on time.csv.

[Paired memory results](results/scout-summary.csv) are generated by
[scout-summary.py](results/scout-summary.py). Each executable runs
its own control F (policy 15, 49 linked medium packets without file
cuts), then rotates the four arms over four measured rounds. The first
round with trial −1 is excluded. Use bench.exe DLL panel threads 4 arms
with 20 threads, also 1 for R46. Negative time changes favor the variant.

| Build and arms | Change | Medium result against same-build F |
|---|---|---|
| R42 FGHI | Mix two surrounding words at ±24, 255 or 1021 bytes into the seed | Saved 118,622–186,697 bytes. All slowed pack and restore. |
| R43 FJKL | Require omitted bytes ≥ (raw + moved) / scale + 2048 per distinct parent, scale 128, 64 or 64 with ±255 context | 22,421–65,804 bytes larger. No pack gain. |
| R44 FMNO | Minimum XOR landmark over 64 bytes at frame-relative multiples of 64, steps 769, 1021 and 1531, scale 128 | 384,397–1,435,793 bytes larger. |
| R45 FPQR | Add ±255 context and use steps 509, 641 or 769 | P saved 69,475 bytes at 2.72% extra pack time. |
| R46 FSTU | Batch 32 or 128 probes and prefetch candidates before extending in order. U also mixes ±8 and uses scale 128. | T kept identical bytes, paired pack −1.90% at 1 thread and −1.24% at 20. U grew by 28,051 bytes. |

In the R46 CPU-only diagnostic the median of five summed scout passes
fell from 35.404 ms to 22.004 ms with T. F, S and T matched all group
fingerprints and removed 24,296,350 raw bytes. F here uses the recompiled
one-at-a-time loop. The percentages do not describe a complete file run.

The [fresh R46 panels](results/desktop-r46/fresh/panels.txt) contain
311 Windows SDK libraries, 140 MSVC DLLs and 1,247 .NET SDK DLLs.
Run fresh.ps1 next to results/validation-files.csv with the R46 bench
path and a new output folder. The script excludes known validation
digests and duplicates among these panels. FKTU at 20 and 1 threads
used 558,538,836 bytes in total per pass. At 20 threads K reduced .NET
pack and restore times 6.02% and 11.73% but grew that stream 144,204
bytes and slowed Windows SDK restore 5.15%. T slowed pack on all three
panels by 1.26–3.65%. U saved 325,079 bytes on Windows SDK but grew
.NET by 39,933 bytes. Keep R41 reference selection.

## R47 through R51, measuring the file pipeline

[File screens](results/input-summary.csv) use the frozen R41 executable
as arm 0. Run io-pairs.exe with the R41 CLI, candidate CLI, panel folder
and an unused scratch folder. Both archives and restored files must
match byte for byte. Run [input-summary.py](results/input-summary.py)
to regenerate the CSV. These are cached-input runs on C with output
flush and launch included. Each 610 MB stream joins 1,000 inputs.

* R47 used T in the file planner. Paired medium pack changed −0.36%,
  two wins in four. In a separate [R41 trace](results/desktop-r47/profile.txt)
  the sum of median waits for the next group was about 0.03 ms on
  medium and 23 ms on easy. The next search overlaps encoding after
  the initial group. The coordinator's writer join excludes worker stalls.
  Run profile/trace-gen.py on R41 and a new folder to reproduce the
  instrumentation. The three traces include warm-up.
* R48 switched back to R41 search. It alternated up to 20 output buffers
  when the previous group occupied 1/8 to under 1/2 of group capacity.
  Peak working set grew 29 MiB for −0.08% paired medium pack time.
  Removed the extra buffers.
* R49 limited each of four concurrent input ranges to 1 MiB per call.
  Medium improved 2.80% while easy slowed 2.02%. R50 used eight ranges
  and up to 4 MiB per call. Easy improved 5.43%, medium slowed 1.16%.
* R51 starts with a wide synchronous read when eligible. The first
  read-ahead uses four lanes. At each handoff the coordinator samples
  whether the byte read has completed. If still outstanding, the next
  read gets eight lanes on machines with at least 16 logical CPUs.
  Smaller than 16 MiB stays serial. Waiting for planning alone does
  not request extra readers. The atomic flag is only a hint. All work
  and errors still join before buffer reuse. No packet or decoder change.
  In the screen, easy and medium won four pairs each (−3.18%, −2.91%).

### R51 rebuilt file trial

[Raw CLI results](results/desktop-r51/final) and
[within-pair changes](results/input-summary.csv) cover an independent
build after extending the I/O tests. Milliseconds and working sets are
medians of four measured runs per arm. Percentages are medians of the
four individual time changes, so they can differ from ratios of medians.

| Panel | Archive bytes, both | R41 → R51 pack ms | Paired pack | Wins | R41 → R51 unpack ms | Peak pack MiB |
|---|---:|---:|---:|---:|---:|---:|
| Easy | 51,020,673 | 122.49 → 120.49 | −2.35% | 3/4 | 152.59 → 150.51 | 232.51 → 236.84 |
| Medium | 222,060,938 | 224.49 → 219.86 | −2.88% | 4/4 | 194.52 → 196.01 | 350.29 → 351.95 |
| Hard | 592,731,707 | 218.14 → 214.09 | −1.88% | 3/4 | 233.93 → 225.95 | 329.30 → 331.97 |
| Random | 610,003,624 | 212.51 → 208.65 | −4.37% | 3/4 | 225.84 → 225.97 | 294.79 → 298.61 |

Keep R51 in the lab. Pack won 13 of 16 pairs at the cost of about
1.7–4.3 MiB more peak working set. There is no consistent restore gain.
This sample cannot separate the effects of first-read width, call size
and feedback, or establish a gain with cold input. The next useful test
is to separate these effects with real storage reads. No claim about
Silesia or the installed multi-file archive follows from this trial.

[Release](results/desktop-r51/final/tests.txt) and
[ASan](results/desktop-r51/final/asan.txt) passed. Both reader variants
passed the [split, 4 GiB, EOF and reuse tests](results/desktop-r51/final/reader-asan.txt).
[File tests](results/desktop-r51/final/round.txt) rejected damaged input,
preserved existing output and left no partial file after truncation.
The [33 executable hashes](results/desktop-r51/executables.txt) matched
between staging and NL Desktop. D58 is R41, D73 and D74 are the R51
screen and rebuilt suite. Every reverse patch through R6 restored its
saved source snapshot exactly.

## R52 and R53, simultaneous NVMe reads and writes

The [four-arm comparison](io-grid.cpp) ran on the desktop C volume
(Samsung 990 PRO 1 TB, NTFS). The [study process](io-study.cpp)
uses FILE_FLAG_NO_BUFFERING on both input and temporary output.
This bypasses the Windows data cache for the timed pack transfers.
Controller caches and filesystem metadata remain in play. Restore
uses the frozen R51 executable, which also generates the reference
archive before the trials. The driver compares every archive and
restored file byte for byte. These runs do not model 1,000 separate
opens, directory creation or small writes.

Run io-grid.exe with the frozen R51 executable, io-study.exe, panel
directory, unused scratch folder and four arm letters. Use ABCD at R52
and AEFG at R53. Each arm runs once for warm-up and once in each of four
positions. Process CPU time includes all threads and showed considerable
variation. ReadTransferCount is a process counter, not an SSD counter.
From results run `python grid-summary.py desktop-r52 desktop-r53 desktop-r56/direct` for
the [paired table](results/direct-summary.csv).

| R52 pack ms | A, 4 large reads | B, R51 policy | C, 8 × 1 MiB | D, 8 × 256 KiB |
|---|---:|---:|---:|---:|
| Easy | 191.75 | 201.13 | 236.62 | 355.21 |
| Medium | 276.03 | 283.78 | 295.22 | 290.89 |
| Random | 278.93 | 298.35 | 278.14 | 283.79 |

A splits each full 80 MiB group into four disjoint 20 MiB requests.
B ports R51's adaptive request widths and sizes to unbuffered input.
C and D use one submitter recycling eight outstanding request slots.
A won 10 of 12 pairs against B. The R51 cached-input gain does not
justify using that same request policy on direct input. C and A were
effectively tied on random. Keep these variants in the study tool.

At R53, E uses eight large reads. F and G add the new packet placement
to A and E respectively. On the random stream A/E/F/G took
282.15/287.29/262.07/260.03 ms. With the same four large reads,
F won all four pairs and cut time 7.34% with 3.81 MiB less peak working
set. The process CPU medians varied from 164 to 281 ms between these
two arms, so this result only establishes a wall-time gain on this run.

## R54, direct packet output

The file packer knows the length of a verbatim packet before encoding
if the codec chooses Direct. Predict that layout for each group and
place the codec destination accordingly, accounting for the 13-byte
skip. After encoding, carry the actual length modulo 4096 into the
next group. While the writer owns a padded slot, prepend the pending
partial sector in reserved space and submit complete sectors from the
packet itself. Retain the tail in staging. When the prediction misses,
normal staging is still valid. No padding goes into the archive and
no payload is read again after its fence has been published.

In the [R54 screen](results/desktop-r54) random pack dropped from
208.14 to 168.63 ms. In the [independent rebuild](results/desktop-r54/final)
random pack went from 205.19 to 158.14 ms (−24.86% paired, all four
wins). Hard did not benefit. In the earlier memory census, the hard
panel used Duo in every 4 MiB frame, while random used only Direct.
Treat this census as a hint, since the file planner can change cuts.

## R55 and R56, actual lengths after compression

R55 reuses the waiting worker pool once packet lengths are known. If
output occupies at least three quarters of the input and at least
16 MiB would move, shift each misaligned packet left within its own slot.
The shift is less than 4 KiB, but the memory traffic is proportional to
the complete packet length. The writer can then submit bulk data without
serially staging the group. Direct packets that already line up cost
no second dispatch. Highly compressed groups retain the staging path.
[R55 vs R54](results/desktop-r55/03-hard.csv) on hard gave 214.33 →
183.01 ms and 3.52 MiB less peak working set. Three of four pairs won.
The first measured pair was slower (212.01 → 229.34 ms).

R56 tracks guaranteed leading space on every job. Check the shift and
reserve for a complete prefix before memmove and check again before
handing the span to the writer. The mixed-stream test forces an incorrect
initial size prediction in three groups, delays the first write, poisons
each reserved prefix and checks the entire stream against normal staging.
The separate study-check and study-asan executables exercise all 4,096
sector phases with synthetic packet payloads, direct read lengths and
error recovery. Run both in a writable NTFS scratch directory.

### R56 desktop verification

Use io-pairs.exe with R51 as control, R56 as candidate and a new
scratch directory per panel. [Raw pairs](results/desktop-r56) and
[summary](results/sector-summary.csv) use the R51 measurement contract.
Run [sector-summary.py](results/sector-summary.py) to regenerate the
table. The driver compares each archive to the R51 warm-up archive
and every restored file to its source. Pack times include launch, cached
input, direct output, final flush and rename. Each row is a single
610,000,000-byte file. Times and peak working sets are medians of four
measured runs. The percentage column is the median of within-pair
changes, which can differ in sign from a ratio of medians.

| Panel | Archive bytes | R51 → R56 pack ms | Paired pack | Wins | Unpack ms | Peak pack MiB |
|---|---:|---:|---:|---:|---:|---:|
| Easy | 51,020,673 | 117.44 → 115.40 | −1.21% | 2/4 | 153.74 → 153.10 | 235.89 → 237.43 |
| Medium | 222,060,938 | 220.36 → 220.24 | +0.64% | 2/4 | 195.06 → 196.82 | 351.64 → 352.24 |
| Hard | 592,731,707 | 219.83 → 182.38 | −16.77% | 4/4 | 226.01 → 224.54 | 333.07 → 330.12 |
| Random | 610,003,624 | 209.28 → 163.85 | −22.05% | 4/4 | 231.03 → 226.38 | 298.65 → 294.67 |

Keep R56 as the next file-path baseline. Little evidence of a change
on easy or medium. The gains on hard and random apply to packing.
Neither the on-disk format nor the decoder changed. The results provide
no improvement to the separate [Silesia codec target](../ast-research/README.md#frozen-silesia-target).

[Release tests](results/desktop-r56/tests.txt), [ASan](results/desktop-r56/asan.txt),
[sector tests](results/desktop-r56/study-asan.txt),
[reader checks](results/desktop-r56/reader-asan.txt) and
[file verification](results/desktop-r56/round.txt) passed.
All reverse patches were checked against their original snapshots
through R6. The [binary list](results/desktop-r56/executables.txt)
maps D74 to R51, D75–76 to R52, D77 to R53, D78–79 to R54, D80 to
R55 and D81–82 to R56.

In a separate [R56 direct-input trial](results/desktop-r56/direct/03-hard.csv)
on hard, A/E/F/G took 284.48/291.14/268.11/278.29 ms. Holding the four
large reads fixed, F won three pairs against A (−5.18% paired time).
The peak dropped from 329.18 to 324.46 MiB, while aggregate process CPU
time rose in all four pairs (351.56 → 656.25 ms median). That counter
includes worker waits that consume CPU, system time and packet movement.
It cannot isolate the cost of the move. Study reducing active workers
or dispatching only the first few packet shifts while writing the rest.
Test the CPU cost in the cached path separately. The four-arm tool
always uses unbuffered pack input, unlike the ordinary R56 CLI.
The 34 staged binary digests matched NL Desktop, and the D74–82 test
directories were checked for leftover archives, temporary output and
benchmark data after completion.

## R57 through R61, finding structure inside a frame

The two offline screens start from independent 4 MiB frames. Run
[inside-audit](inside-audit.cpp) and [split-audit](split-audit.cpp)
with the installed DLL path and a 610 MB panel directory. Direct their
CSV output to separate files. The R56 engine and backend produced
the [removal records](results/desktop-r57/removal) and
[tree records](results/desktop-r57/tree). Run [region-audit.py](results/region-audit.py)
to recompute these figures.

* Within-frame removal samples one in sixteen keys by hash and extends
  exact nonconstant runs. Keep up to 16 runs of at least 1 KiB.
  The original packet and the Duo residual were each compressed and
  decoded. The residual was expanded and checked against every source
  byte. The proposed wrapper is a size model with 32 fixed bytes,
  12 per run and the smaller of raw and encoded residual sizes.
  With a 4 KiB minimum distance, savings were 39,911 bytes on easy,
  −343,779 on medium, 570,314 on hard and zero on random. Increasing
  distance to 128 KiB still grew medium by 231,454 bytes. Reject.
  In one hard frame a 1,912-byte removal predicted 56,270 bytes saved,
  suggesting an effect from changing the backend's input distribution.
* A separate diagnostic compressed and decoded every node of a binary
  partition down to 128 KiB, 36,600 nodes across four sets. On the 145
  full frames per panel the cost model charges the smaller of raw and
  Duo sizes plus eight bytes per leaf and a 20-byte penalty for choosing
  a partition. Choosing the best tree after measuring all nodes could
  save 28,640 / 917,149 / 2,489,567 / 0 bytes. These are model results.
  The actual workflow includes headers, queue changes and shared history.
  Among 22 hard frames where one half crossed the Duo histogram threshold,
  21 benefited from bisection and one lost 239,872 bytes.

### Timed planner experiments

[parcel.cpp](parcel.cpp) runs the real file planner and codec pool on
resident inputs with the 80 MiB scheduling groups. It counts file framing
and alias codes, times planning, pack including planning, and restore,
then checks the source and restored bytes outside the timer. The inputs
are immutable so links use scratch. No I/O, final output assembly,
reader overlap or disk alignment pass is timed. These rates are separate
from bench.exe and lzbench. Use the same DLL and panel paths followed by
thread count, 4 and the arms. Mode 0 uses R56 cuts. Rotate 0123 at
R57–60 and 01 at R61, with one warm-up each. Results are in
[region-summary.csv](results/region-summary.csv), generated by
[region-summary.py](results/region-summary.py). Percentages are medians
of changes within matched trials.

* R57 considered a half cut only when the original cut was absent,
  the quick weight was below 12 and the parent high-nibble spread below
  8192. Child thresholds were 8192, 12288 or 16384. The first saved
  623,953 bytes on hard but cost 3.17% at 20 threads and slowed random
  6.09%. R58 added a SIMD signal gate, tested preserving common runs
  across the cut and tested quarter splits. Hard single-thread pack
  slowed 15.63–25.71%. The guard did not recover bytes in that trial.
* R59 isolates a high-signal 256 KiB region. Test peak spread thresholds
  of 131072 or 65536, then 65536 with one strong neighbor on each side.
  The third saved 579,420 bytes at 2.59% more single-worker pack time.
* R60 first examines four 32-byte windows per cell for zeros and
  lag-four equality. Only promising cells receive the full 16 probes.
  The peak needs 24 hits and the parent must still qualify for the
  sparse route. Include a strong adjacent cell on each side if present.
  Thresholds 131072 / 65536 / 32768 saved 476,808 / 524,508 / −301,462
  bytes on hard. Keep the most selective rule for R61. Reserve packet
  slots before any cut. The current private format is unchanged.

### R61 independent evaluation

Fix the R60 most selective rule before the following runs. All entries
include framing. Report the median of four within-pair time changes.
Negative values mean less time. The [610 MB memory panels](results/desktop-r61)
kept the same bytes on easy, medium and random. Hard went from 159 to
167 packets and 592,731,707 to 592,254,899 bytes. Single-worker pack
and restore changed +0.09% and −1.28%. At 20 workers the changes
were −0.69% and −0.28%. The best R60 timing did not repeat.

For [separate validation](results/desktop-r61/validation) run
region-panels.ps1 with parcel.exe and a new output directory, with
results/validation-files.csv next to the script. The script excludes
known digests and exact duplicates, records the input hashes and deletes
its scratch streams. The last row is a synthetic mix reusing bytes
from the first two panels. Do not count it as independent evidence.

| Memory panel | R56 bytes | R61 change | Pack, 1 / 20 workers | Restore, 1 / 20 workers |
|---|---:|---:|---:|---:|
| 15 CABs | 220,302,287 | +1,400 | +1.32% / +2.22% | +3.28% / +0.76% |
| 282 drivers | 72,351,064 | +92,408 | +0.64% / −1.91% | −0.19% / +2.29% |
| 84 PDBs | 36,464,685 | 0 | +0.07% / +1.61% | +0.20% / −0.58% |
| Interleaved CAB and driver ranges | 231,667,806 | −600,885 | +5.14% / +2.47% | +3.46% / −4.48% |

The [file comparison](results/desktop-r61/files) used io-pairs.exe
against R56 with --per-arm on hard only. All original bytes matched.
On hard, median pack rose from 186.04 to 188.24 ms and restore from
225.91 to 230.35 ms. Peak working sets grew from 329.57 to 338.59 MiB
and 205.91 to 213.87 MiB. The added cuts saved 0.0804% of archive
bytes for +1.21% paired pack and +1.97% paired restore time.

### R62 decision

Retain the R56 default and keep the region specialization accessible
in parcel.exe and the test suite. The normal CLI has no runtime
choice. A mixed-block signal alone is insufficient evidence for
sacrificing history and additional packet slots. The next investigation
should measure the cost of splitting an existing boundary separately
from the gain due to routing, including the loss of cross-cut references.
Use new validation inputs for any revised decision rule. Keep the
frozen Silesia corpus out of this work.

The [cross-version test](results/desktop-r62/cross.txt) built
[verify-region.cpp](results/verify-region.cpp) with the io-pairs
flags and Gen3 include directory. R62 generated exactly the R56
archive on hard. R56 and R62 both restored the R61 archive. R61
restored the R62 archive and R62 restored R56. Every comparison
checked all 610,000,000 input bytes. The R62 [parcel smoke test](results/desktop-r62/parcel.csv)
reproduced both packet fingerprints. Its one timed pass is only
a correctness check. [Tests](results/desktop-r62/tests.txt) and
[ASan](results/desktop-r62/asan.txt) covered 48-slot saturation and
partial groups. Reader and sector suites passed, as did the damaged
file and overwrite tests. The [35 executable hashes](results/desktop-r62/inventory.txt)
matched between staging and NL Desktop. D83–84 are the two audits,
D85–88 the R57–60 trials, D89–91 the R61 measurements and D92 the
R62 verification. Reverse patches were checked through R6.

### R63 separating parser selection from packet boundaries

The [audit](route-audit.cpp) uses a [private build](route-build.ps1)
of the installed Duo encoder with a per-thread selector. D93–94 cover
the union of both planners' input ranges on NL Desktop. On logical CPU 0
rotate stock, sparse (42), binary (74) and text (77) after one warmup.
Each of 629 ranges saw four orders. All 12,580 packets were decoded
with installed 1.1.77 and compared with their source. Stock and forced
native choices also had to reproduce the installed encoder bytes exactly.
These isolated timings exclude inter-packet references and planning.
Run [compare.py](results/desktop-r63/compare.py) to compute the sums.

| Hard, all framing in bytes | R56 cuts | R61 cuts | Difference |
|---|---:|---:|---:|
| Stock per packet | 592,731,707 | 592,254,899 | −476,808 |
| All sparse | 593,995,043 | 593,996,631 | +1,588 |
| All binary | 589,448,262 | 589,453,074 | +4,812 |
| All text | 590,457,393 | 590,443,144 | −14,249 |

At fixed sparse routing the boundary cost is +1,588 B. The remaining
−478,396 B includes routing and its interaction with boundaries.
Forcing binary on all 134 stock sparse packets saves 3,283,445 B
but their summed median pack time rises from 67.1 to 210.0 ms.
Random gains nothing. Avoid switching whole sparse blocks unconditionally.
On medium, explicitly excluding links gives 229,746,287 B. The real
planner with 53 links produces 222,060,938 B. The audit's per-range
results must not be substituted for that archive.

### R64 text mixed with binary content

On easy, forcing text for the 42 binary packets saves 206,583 B. On
medium it adds 30,428,605 B. The [D95 signals](results/desktop-r64/signals)
show why long repeats alone are risky. Requiring 32 repeated 16-byte
strings in 4 KiB of samples selects nine medium blocks. All nine
grow, by 1,250,477 B combined. A different decision tests 32 dispersed
128-byte windows for at least half printable ASCII and at most 32
nonzero C0 control bytes excluding tab, LF and CR. Arm 1 uses that alone.
Arm 2 additionally requires 32 exact 8-byte repeats, skipping zero and
adjacent identical 32-bit words. Hash slots only select candidates.

Both alternatives saved 203,828 B on [easy](results/desktop-r64) and
7,516 B in Edge resources on [904 separate files](results/desktop-r64/validation).
The other seven streams kept their fingerprints. In the [D98 challenge](results/desktop-r64/check.txt),
interleaving printable bytes and zero grew a 4 MiB input's payload from
2,233,460 to 2,500,758 B under arm 1. Arm 2 avoided every observed
regression in this challenge. Reject arm 1. These are sampled heuristics
and a size improvement on arbitrary inputs is not guaranteed.

### R65 classify once per Duo call and validate repeat evidence lazily

[Arm 3](route-run.hpp) computes the stock decision once for inputs of
at least 128 KiB and passes it into both internal decisions. It never
caches a pointer across calls. Arm 4 additionally inspects only stock
binary blocks and switches to text after both R64 tests pass. It stops
on the 33rd disallowed control or the 32nd confirmed pair. The latter
uses an 8 KiB table on the worker stack. No file extension, name or
dataset identity is used. The experiment uses separate encoder and
decoder contexts in every arm. Peak application RAM was not measured.

[D99](results/desktop-r65/summary.txt) and [D100](results/desktop-r65/validation/summary.txt)
ran on NL Desktop. Entries below are medians of six timed runs after
one warmup per arm, rotating 034. All sizes include the file header,
group tables, packet headers, references and integrity data. Input
and output are memory resident. Planning and linking are timed.
Verification and fingerprinting are excluded. Units are milliseconds.

| Input | Stock bytes | Arm 4 bytes | Pack 1T stock → 4 | Pack 20T stock → 4 | Restore 20T stock → 4 |
|---|---:|---:|---:|---:|---:|
| Easy | 51,020,673 | 50,816,845 | 404.45 → 396.47 | 47.90 → 47.61 | 22.44 → 21.76 |
| Medium | 222,060,938 | 222,060,938 | 1,107.35 → 1,091.99 | 142.39 → 139.18 | 56.93 → 57.46 |
| Hard | 592,731,707 | 592,731,707 | 145.50 → 142.52 | 41.51 → 42.12 | 27.46 → 26.88 |
| Random | 610,003,624 | 610,003,624 | 59.95 → 59.16 | 19.60 → 19.54 | 18.49 → 18.43 |
| Edge PAK, repeat validation | 51,129,627 | 51,122,111 | 249.55 → 248.54 | 26.77 → 26.20 | 9.24 → 9.29 |
| Windows Kits XML | 17,440,986 | 17,386,230 | 131.08 → 128.84 | 15.54 → 14.05 | 6.73 → 6.76 |
| Localized MUI | 12,202,756 | 12,202,756 | 87.06 → 87.52 | 14.32 → 14.60 | 5.54 → 5.50 |
| Studio XML | 783,379 | 783,379 | 5.11 → 5.07 | 4.55 → 4.43 | 1.77 → 1.39 |

Arm 3 matched the stock fingerprint on every input. Its 20T pack
time varied in both directions. On the four development streams its
paired median change ranged from −1.50% to +1.54%. Do not infer a
universal speedup from this. Arm 4 reproduced R64 arm 2 on all common
streams. The last three rows are newly held out, totaling 3,014 files.
The JSON set was below the 4 MiB cutoff and skipped. See [input hashes](results/desktop-r65/validation/panels.txt).
Every trial was restored through the installed Duo decoder for Duo
payloads and the Gen3 reader for other packet types. A full byte
comparison checked 119,160,469,680 B in D99–100 including repeated
passes. The [instrumented caller](results/desktop-r65/validation/check.txt)
passed 4,096 scalar comparisons and 180 round trips. The loaded DLLs
were release builds without ASan. No R65 regression occurred in the
36 stress cases. Keep arm 4 for further testing. No production DLL,
normal Gen3 CLI, reader or wire format changes. A next step is to
limit binary search to structured subranges of otherwise sparse packets,
preserving history across the transition. Keep the Silesia target open.

### Reproduction of R63–65

* Run route-build.ps1 with -Scratch pointing to a new directory. Use
  its route.dll only in the test working directory. Build route-audit.cpp,
  route-map.cpp and parcel.cpp with the bench flags. Add /DROUTE_TRIAL
  to parcel.cpp for route-pack.exe (R64) or route-fast.exe (R65).
  Build route-check.cpp with /fsanitize=address /Zi. Supply an absolute
  path to the installed FW3Ast.dll for each test.
* For each development directory run route-audit.exe DLL .\\route.dll
  PANEL 4 (D93–94), route-map.exe PANEL (D95), then the parcel variants
  with DLL PANEL THREADS 6 ARMS. Use 20 and 1 threads, 012 for R64
  (D96) and 034 for R65 (D99). Use route-panels.ps1 with the relevant
  benchmark and a fresh output directory for D97 and with -Fast for
  D100. Stage results/validation-files.csv next to this script. Only
  digests, counts and measurements are collected. D98 and D100 run
  the instrumented checks with DLL as their only argument.
* Run results/route-summary.py RESULT_DIR results/desktop-r61 on each
  measurement directory and its validation directory separately. The
  percentages are medians of within-round time changes. The times
  in the table are medians of the raw times. The [16 staged binary hashes](results/desktop-r65/inventory.txt)
  matched NL Desktop. Reverse patches restored all recorded snapshots
  through R6 byte for byte.

### R66–68 recover interrupted copies in sparse blocks

The [sparse parser](sparse.hpp) keeps the 4 MiB history and the installed
151/244 format. It reuses the 14-bit position table, original digest,
minimum length of 12 and the compact distance records. For an existing
distance, a 32-byte AVX2 equality mask becomes a set of possible 12-byte
starts using intersections at shifts 1, 2, 4 and 8. Exact extension is
bounded by both the source and the remaining gap. The decoder is unchanged.

* [R66](results/desktop-r66/summary.txt), D101. Inserting continuations
  immediately after a match moves the next search origin. A two-sided
  search saved 350,180 B on hard but made 25 of 134 packets larger.
  The backwards-only pass saved 126,917 B with no packet growth.
* [R67](results/desktop-r67/summary.txt), D102. Wait until the next match
  has been chosen. Search forward inside the literal gap at the preceding
  distance, then backward at the new distance. Store up to four reverse
  hits in ascending order. A second overlapping vector checks for starts
  20–40 bytes after the gap starts. Arm 4 saved 399,230 B. It reduced
  133 packets, left one alone and retained the original match boundaries.
  Extra records cost at most nine bytes for at least twelve bytes removed.
  A forward hit retains the previous distance. A backward hit sets the
  upcoming distance. The original record's gap can only shrink.
* [R68](results/desktop-r68/summary.txt), D103. Combine the bounded pass
  with the older adjacent-byte signal described in
  [island-cluster.md](../ast-research/island-cluster.md). Arm 3 saved
  823,369 B across all 134 packets, but summed median encode time rose
  from 49.51 to 53.77 ms. Raising the combined threshold to four in
  a 64-byte region grew two packets, one by 41,218 B. Reject that rule.
  Requiring triple equality saved just 16,119 B beyond R67.

The [audit](sparse-audit.cpp) pins one worker to CPU 0. Arms 0 and 1
are the installed DLL and a direct reconstruction of the sparse path.
Both must match the installed packet byte for byte. All arms are
decoded by the installed DLL, followed by a complete input comparison.
Use the matching snapshot for each audit. D101 used MSVC, D102 onward
used clang-cl. Timing comparisons are within one run only.

### R69–70 memory tests and exact paired scanning

[R69](results/desktop-r69/summary.txt) used the R65 text rule in every
arm. On profile 42, arm 4 uses the original DLL path, arm 5 fills gaps,
arm 6 adds the adjacent-byte signal. An extra 64 KiB table is allocated
per worker entering the experimental sparse path. R69 arm 6 produced
591,908,338 B on hard but added 5.32% paired single-worker pack time.
The other three development inputs retained their original fingerprints.

R70 filters two 32-byte groups independently and joins their position
masks into one 64-bit word. When a match from the first group reaches
the next group's boundary the scan resumes at the actual match end.
This avoids a second ballot on most empty groups and preserves search
order. [D107](results/desktop-r70/kernel/summary.txt) checked all 134
packet fingerprints against the single-group variants. Summed median
pack times fell from 50.16 to 45.48 ms for gap filling and from 54.31 to
50.52 ms with the adjacent-byte signal. The DLL measured 49.79 ms.

[D108](results/desktop-r70/summary.txt) ran 12 rotations after warmup.
The following are independent time medians in ms, including framing,
planning and linking. Durations in the summary files also have paired
percentage changes. All affected full archive fingerprints matched R69.

| Hard 610 MB | Bytes | Pack 1T | Restore 1T | Pack 20T | Restore 20T |
|---|---:|---:|---:|---:|---:|
| R65 | 592,731,707 | 145.43 | 69.33 | 42.53 | 26.53 |
| R70 arm 5 | 592,332,477 | 140.47 | 69.21 | 41.89 | 26.54 |
| R70 arm 6 | 591,908,338 | 144.84 | 68.47 | 41.62 | 26.11 |

Arm 6 won 7/12 paired 20T pack and 8/12 restore rounds. Its 1T pack
won only 5/12, with a +0.70% paired time change. On random the single
worker gain precedes the new search, since the no-reference shortcut
is taken. The executable also changes the compiler and dispatch path.
Do not attribute that result to the new matcher.

[D106](results/desktop-r69/validation) and [D109](results/desktop-r70/validation)
checked eight .NET packages, 34 JPEGs and 14 CABs with six rotations.
The CAB group reuses earlier inputs. Two roots had insufficient data.
Arm 6 saved 84,500, 19,726 and 21,797 B respectively. Timing was mixed.
The JPEG group added 11.68% paired 1T pack time. [D109 ASan](results/desktop-r70/validation/check.txt)
tested shifts, overlaps, tails and both store paths on 384 inputs.
All 3,840 restores matched and all 5,236 corruptions were rejected.
Paired and unpaired output was identical. The encoder and caller were
instrumented. The installed decoder remained a release binary.

### R71 file comparison and decision

Use the same experimental backend in the file CLI by defining ROUTE_FILE
at compile time. This places the private DLL next to the lab executable
and loads it by absolute path. The installed decoder has a separate
context. The normal build uses the installed API only. No user choices
or new wire types were added.

NL Desktop, 610,000,000 bytes, one joined file on local NVMe. Each pair
includes one warmup and four alternating timed trials. Each row has
its own contemporaneous arm 4 control. Times include launching the CLI,
reading and publishing the result. Comparison is outside the timer.
Peak working set columns are medians in MiB for the candidate.

| Arm | Archive bytes | Pack ms, control → candidate | Restore ms, control → candidate | Peak pack / restore |
|---|---:|---:|---:|---:|
| [5, D111](results/desktop-r71/light/03-hard.csv) | 592,332,477 | 190.01 → 189.70 | 230.11 → 231.84 | 360.04 / 228.02 |
| [6, D110](results/desktop-r71/03-hard.csv) | 591,908,338 | 194.05 → 198.91 | 235.03 → 232.59 | 357.63 / 228.04 |

Arm 6 saved 0.139% but lost all four file pack comparisons. Its median
within-round changes were +1.54% pack and −1.28% restore. Arm 5 saved
0.067% and won two pack comparisons and one restore comparison. No
general file speedup is established. Keep both candidates experimental.
The [arm 5](results/desktop-r71/light/cross.txt) and [arm 6](results/desktop-r71/cross.txt)
archives restored through the previous R62 CLI and the arm 4 CLI.
The unchanged verifier prints historical role names. Each log starts
with their mapping. Arm 4 output matched R62 byte for byte on this input.
Both candidates read that output. These checks cover the experimental
single-stream .ag3 format only.

Next separate worker CPU time, critical path and output stalls per group
on the file job. Account for the dual-DLL cost before changing defaults.
Preserve the gap-only option as the lower-risk size policy. Adjacent
landmarks can displace other matches despite positive results here.
This experiment does not establish any new Silesia result.

### Reproduction of R66–71

* Restore the desired snapshot. Use the build.ps1 include paths and
  vcvars64 environment. For clang-cl compile with /c /O2 /std:c++20
  /EHsc /MD /DNOMINMAX /DNDEBUG /clang:-O3 /clang:-march=x86-64-v3
  and use MSVC link on the resulting object. D101 and ASan checks used
  the MSVC build.ps1 flags instead. Keep the R63 route.dll in the same
  directory as each parcel or experimental CLI executable.
* D101–103 and D107 run sparse-audit.exe DLL PANEL ROUNDS with hard.
  Use six rotations for D101–103 and twelve for D107. Run
  results/sparse-audit.py on each result folder. Columns after the arm
  are payload bytes, delta, record count, smaller and larger packet
  counts, minimum and maximum byte change, and sums of per-packet median
  encode and decode times in ms.
* D104 and D108 compile parcel.cpp with /DROUTE_TRIAL /DSPARSE_TRIAL.
  Use DLL PANEL WIDTH ROUNDS 456 at widths 20 and 1. D104 covers all
  four panels with six rotations. D108 covers hard and random with
  twelve. D106 and D109 use route-panels.ps1 -Sparse with the bench path,
  fresh output directory and results/validation-files.csv staged alongside
  the script. Run results/sparse-summary.py or results/sparse-pairs.py
  with the result folder and results/desktop-r65. D105 and D109 also
  run sparse-check.cpp built with /fsanitize=address /Zi with the
  installed DLL path as its sole argument.
* D110 and D111 build main.cpp with /DROUTE_FILE=4 for the reference
  and 6 or 5 for the candidate. Run io-pairs.exe REF CANDIDATE PANEL
  NEW_FOLDER --per-arm, then verify-region.exe R62 CANDIDATE REF PANEL
  OTHER_NEW_FOLDER. Run results/sparse-file.py on each result directory.
  Output includes independent medians, median paired change in percent
  and candidate win count. [All 26 binary hashes](results/desktop-r71/inventory.txt)
  matched NL Desktop. The reverse chain restored each archived source
  snapshot through R6. No benchmark data files remained in D101–111.

### R72–75 file pipeline

All runs used NL Desktop, local NTFS, one joined 610,000,000-byte
stream per panel, cached input during pack and aligned uncached bulk
output with flush and publish. The driver launched a fresh process for
each command. The warmup archive was retained per arm when needed.
Each measured archive was compared byte for byte with the appropriate
reference and each restore was compared with the entire joined input.
Independent time medians differ from medians of within-round changes.
Four measured pairs per panel support a screening decision only.

**R72, D112.** The [trace generator](trace-pack.py) captures monotonic
timestamps and thread cycle counts in memory and writes the CSVs after
commit. See [group times](results/desktop-r72/groups.csv), [packet times](results/desktop-r72/jobs.csv)
and [summary](results/desktop-r72/summary.txt). The R71 regression did
not consistently reproduce. Candidate worker cycles in the codec rose
from 1,128 to 1,153 million on hard while internal duration through
commit fell from 164.52 to 162.95 ms. This excludes process teardown
and report writing. Actual output calls took 114.15 ms in aggregate in
arm 6. Realignment moved 591.91 MB in 16.21 ms. Both overlap other
phases. No single cause can be assigned to the earlier four losses.
The trace did expose unnecessary waits behind the previous writer.

**R73, D113–114.** Some groups have 24 jobs after cuts. Alternating only
slots 16–19 leaves slots 20–23 waiting near the end of a write. In
[Packets::bind](stream.hpp), swap the last four overlapping physical
owners with unused spares. The old spans stay valid. Each other reused
slot must wait for its own writer index. Slots above the old count are
immediately available. The previous writer joins before a new writer
starts. The spare budget stays at four. The [uninstrumented pairs](results/desktop-r73/times.txt)
improved hard pack from 191.28 to 184.60 ms in all four runs with
identical archives. In a [separate trace](results/desktop-r73/trace/summary.txt)
total worker waits fell from 706.04 to 627.45 thread-ms and time inside
the worker pool fell from 100.13 to 89.10 ms. Thread-ms sum overlapping
intervals. Writer join rose from 11.88 to 14.42 ms.

**R74, D115.** The experimental file path now creates one DLL context
per worker for the requested direction. Packing uses route.dll beside
the executable. Restore uses only the installed decoder. The in-memory
comparison harness still requires both. [Against R73](results/desktop-r74/times.txt)
hard pack improved from 182.62 to 176.07 ms and peak working set fell
from 359.44 to 327.62 MiB. Easy pack improved from 121.16 to 114.60 ms.
The two-DLL overhead was specific to the experimental file path.

**R75, D116.** On machines with eight or more logical processors, the
CLI starts a full 80 MiB first read concurrently with loading the codec
and creating workers. The async reader owns the allocation and performs
positioned reads only. Consume the future before advancing the cursor.
The future is destroyed before the input handle even on setup failure.
Subsequent reads recycle the buffer. [Against R74](results/desktop-r75/times.txt)
hard pack fell from 177.13 to 173.70 ms with four wins. Random split
the four pairs, +0.10% paired time. No consistent random benefit.

**R75, D117.** [ASan pipeline checks](results/desktop-r75/checks/pipeline.txt)
cover all 2,401 transitions between 0 and 48 slots, disposal with a read
in flight, an injected short read with unchanged cursor, successful retry
and partial tail. This is scope exit during setup, not process termination.
[Core ASan tests](results/desktop-r75/checks/core.txt) cover delayed and
failing writers, references, damaged data and recovery. External DLLs
were release builds. [Experimental](results/desktop-r75/checks/round.txt)
and [normal](results/desktop-r75/checks/plain.txt) CLI round trips cover
truncation, overwrite protection, corruption, empty input and tails.

**D118 combined file test.** Compare the R71 arm 4 file executable with
R75 arm 6 using the same source, disk and measurement driver. See the
[raw pairs](results/desktop-r75/combined) and [summary](results/desktop-r75/combined/summary.txt).
Each value is the median of four timed process launches. The final two
columns show peak working sets in MiB. Time columns are in milliseconds.

| 610 MB | Pack | Restore | Pack wins | Pack peak | Restore peak |
|---|---:|---:|---:|---:|---:|
| Easy | 120.61 → 111.91 | 161.04 → 154.35 | 4/4 | 259.20 → 229.79 | 151.51 → 129.32 |
| Medium | 227.09 → 213.92 | 201.12 → 197.10 | 3/4 | 383.64 → 353.98 | 178.82 → 156.68 |
| Hard | 189.07 → 176.37 | 230.46 → 224.31 | 4/4 | 358.46 → 329.57 | 228.07 → 205.79 |
| Random | 169.09 → 162.30 | 226.19 → 224.19 | 3/4 | 324.26 → 294.84 | 211.82 → 189.62 |

Arm 6 reduced the hard archive from 592,731,707 to 591,908,338 B.
Easy, medium and random stayed at 50,816,845, 222,060,938 and
610,003,624 B. Arm 6 won 14 of 16 pack and 11 of 16 restore pairs.
The two binaries differ in both the codec and file path. Lower RAM
includes dropping the redundant research DLL and its contexts.

**D119, same file pipeline.** Both executables use R75. Compare
[arms 4 and 6 on hard](results/desktop-r75/codec/03-hard.csv). Arm 6
retains the 823,369 B saving. It won one of four pack comparisons and
two of four restore comparisons. Paired time changes were +1.18% and
−0.22%. The independent pack medians were 171.45 and 171.09 ms, which
hide the large reversal in pair 2. Credit the size reduction to sparse
search. The evidence for faster file processing concerns scheduling
and initialization. Keep the codec experimental. Production 1.1.77
and the frozen Silesia comparison were outside this test.

### Reproduction of R72–75

Use the R71 compiler flags, the isolated R63 route.dll, the installed
decoder and io-pairs.exe in fresh folders. For D112, generate both
instrumented mains with trace-pack.py NEW_DIRECTORY from R72. Compile
with ROUTE_FILE=4 and 6. Use --per-arm. Seed groups.csv and jobs.csv
with the column headers from the archived results before launching
the driver in that directory. The generator handles at most 64 groups.
Run results/pack-latency.py FOLDER to summarize traces. For D114 compare
R72 and R73 with ROUTE_FILE=6 for both. In the R73 generated main
replace timeline::report(ROUTE_FILE) with timeline::report(73) for
labeling only. Skip --per-arm on identical-wire comparisons.

* D113, D115 and D116 compare adjacent snapshots R72/R73, R73/R74
  and R74/R75. The first control was the archived R71 arm 6 executable,
  since R72 adds only the generator. All use arm 6, without tracing.
* D117 builds pipeline-check.cpp and check.cpp with MSVC ASan and
  runs both. Supply the installed DLL path to check.cpp. Run
  roundtrip.ps1 with the R75 arm 6 CLI and again with a normal R75
  CLI, the baseline directory and separate new work directories.
* D118 and D119 use --per-arm. D118 uses R71 arm 4 and R75 arm 6.
  D119 uses R75 for both. Run results/pack-summary.py FOLDER for time
  and working set medians, paired percentage changes and win counts.
  [All 33 staged hashes](results/desktop-r75/inventory.txt) matched
  NL Desktop. No benchmark data files or workers remained. Reverse
  patches verified through R6.

For the next investigation, the hard job still moves nearly the entire
encoded stream during sector alignment. Test whether the known prefix
can be aligned while other packets are waiting for their slots. Keep
the exact wire image and the reader intact. Verify on low-ratio and
high-ratio data before drawing a throughput conclusion.

### Installed Gen2 and R75, D121

[Full CLI measurements](results/desktop-r75/gen2) on NL Desktop with
20 logical processors. Run [gen2-pair.py](results/gen2-pair.py) with
a fresh output .cpp path. Compile that source as for io-pairs.cpp. Run
the generated driver with installed fw3.exe, R75 arm 6 lead75.exe, one
baseline directory and a fresh work directory. Repeat for all four panels.
Use [gen2-summary.py](results/gen2-summary.py) on the directory containing
the four CSV files. Arm 0 is installed 1.1.77 with --threads 20. Arm 1
uses the automatic 20 workers of R75. [Hashes](results/desktop-r75/gen2/binaries.txt)
identify both builds. D120 was discarded during warmup because the
driver did not expect the additional trial directory on Gen2 extraction.

Each input joins 1,000 parts in numeric order. One untimed warmup and
four alternating pairs per panel. Include process launch, filesystem
operations and exit, with each application's own caching, verification
and flush behavior. Verify all restored bytes immediately after each
pair of commands outside timing. All 40 restores passed including warmups.
Native .ast contains file metadata, whereas .ag3 represents a byte
stream. The reader for .ag3 uses the installed Duo decoder for Duo data.
This measures the single-file experience and cannot establish tree
performance or an isolated codec ranking.

| Panel | Pack ms Gen2 → R75 | Restore ms Gen2 → R75 | R75 archive minus Gen2, bytes |
|---|---:|---:|---:|
| Easy | 112.55 → 106.47 | 176.66 → 145.61 | −118,100 |
| Medium | 170.19 → 195.17 | 193.03 → 184.61 | −7,632,713 |
| Hard | 203.26 → 167.91 | 198.45 → 223.04 | −1,028,569 |
| Random | 219.83 → 158.10 | 199.43 → 218.84 | +526 |

The [sums of per-panel medians](results/desktop-r75/gen2/summary.txt)
give −11.08% pack time, +0.59% restore time, −0.59% archive bytes.
R75 won 12 of 16 packs and 8 of 16 restores. Restore peak working
set medians rose from 60–76 to 129–206 MiB. Prioritize the medium
encode path and hard/random restore pipeline in further experiments.

## R76–81, ownership of the input during mapped encoding

**R81 adopted for the Gen3 file experiment.** The private encoder can
transform an exclusively owned input in place. The installed 1.1.77
library and the reader are unchanged. Rebuild route.dll with
[route-build.ps1](route-build.ps1) for the standalone arm 6 application.
A missing AstPackOwned export fails setup. The standard pack entry
point still treats its input as immutable.

* [R76](results/desktop-r76/README.md) cut aggregate output waits
  without a reproducible medium gain. [R77](results/desktop-r77/README.md)
  moved landmark work into idle packet storage. Both were rejected.
* [R78](results/desktop-r78/README.md) isolated the first two targets.
  Repeat search used 946.28 worker-ms and the reversible address
  transform including checksumming and copying used 169.65 worker-ms
  on medium. These are sums across concurrently running workers.
* R79 [prefetched both continuation slots](results/desktop-r81/prefetch/scout.patch)
  when an additional pair was in bounds on route 650. [D136](results/desktop-r81/prefetch/times.txt)
  lost three of four pairs at +1.44% paired pack time. Reject.
* R80 allowed writable input only on prepared groups, after the first
  group. Medium peak fell by about 54 MiB in [D137](results/desktop-r81/prepared)
  and [D138](results/desktop-r81/prepared-reversed). Peak remained
  higher than necessary because some first-group jobs still touched
  a full private copy.
* R81 passes the exact writable span down the call stack. Plain jobs
  require no outstanding readers in the cohort. A scanner publishes
  the final gate with release ordering, and the consumer checks it
  with acquire ordering. If still busy, use the read-only path.
  Linked jobs already wait for their last reader before shifting
  their gaps. Pass just the compacted region. The original input
  digest precedes compaction. The library accepts a writable span only
  for the same pointer and size during one synchronous call. Each
  transformed 16 KiB tile enters the input digest before any changes.
  Fallback paths, page literals, and read-only caller data keep their
  existing buffer semantics. Never pass a mapped source file as disposable.

### Results against R75 on NL Desktop

[Paired results](results/desktop-r81/combined.txt) from the same CLI
driver. Each row combines four timed pairs per arm assignment with
one untimed warmup per executable per session. Pack and restore columns
are elapsed medians in ms. Peak is the median of per-process peak
working sets in MiB during packing. Wins compare individual pack pairs.

| 610 MB input | Pack R75 → R81 | Restore R75 → R81 | Peak R75 → R81 | Pack wins |
|---|---:|---:|---:|---:|
| Easy | 109.32 → 110.67 | 146.54 → 142.58 | 229.75 → 229.84 | 3/8 |
| Medium | 196.25 → 188.71 | 184.79 → 187.58 | 353.28 → 273.65 | 7/8 |
| Hard | 172.34 → 171.25 | 224.14 → 225.90 | 329.38 → 328.67 | 6/8 |
| Random | 158.22 → 158.99 | 221.24 → 216.83 | 294.83 → 294.77 | 3/8 |
| System DLLs | 188.99 → 184.88 | 180.09 → 178.71 | 356.59 → 313.26 | 6/8 |

The decision is driven by lower peak memory in all 16 medium and DLL
pairs and faster packing in 13 of them. Working set and virtual
allocation differ. The fallback retains its scratch reservation.
Easy and random packing slowed slightly. Medium and hard restore
medians also rose. No restore optimization is claimed. The DLL panel
is separate from the four development sets and was also used in R76.
All 100 restores in this comparison matched their input. The archives
matched R75 byte for byte. These are single-stream results only.
[D144](results/desktop-r81/deep/summary.txt) measured 114.08 worker-ms
for the mapped transform compared with 169.65 in D135. Match search
still took 941.74 worker-ms and is the next target.

### Reproduction and checks

* Use [R75](results/desktop-r75/to-r81.patch) in reverse on a copy of
  the R81 lab sources, or check out commit 3fb8619. Keep each executable
  beside its own route.dll. The control for D134–144 is lead75.exe in
  Gen3D134. [Staged binary hashes](results/desktop-r81/inventory.txt).
  The first R81 binary used an incremental library build. The second
  used a clean library build. Their executable code sections matched.
* Run io-pairs without --per-arm. D139 puts R81 second in
  [panels](results/desktop-r81/panels) and D141 puts R81 first in
  [reversed](results/desktop-r81/reversed). For D142 and D143 run the
  [DLL panel script](results/desktop-r76/independent.ps1) with the
  R75 and R81 executable paths in that order, then the reverse order.
  Both manifests matched D130. Run [paired.py](results/desktop-r81/paired.py)
  to normalize assignment order. D144 uses the R78 deep.py generator
  on R81 with the R81 library and the two instrumentation defines.
* [D140](results/desktop-r81/checks) used the D117 suite plus
  [owned-check.cpp](owned-check.cpp) built with the same MSVC ASan
  settings as pipeline-check.cpp. Pass the installed FW3Ast.dll path.
  Guard regions and immutable retries passed for 64 mutable transforms.
  Linked jobs at 1, 2, 7 and 20 workers produced the same packets and
  decoded bytes. The separate DLLs were release builds outside ASan.

## R82–89, recovering the full skipped suffix

**R88 adopted for the standalone Gen3 encoder.** Only mapped continuation
probes can move a recent match back by a second byte. The three-byte
walk can miss this byte. The [experiment and reproduction notes](results/desktop-r82/README.md)
include unsuccessful alternatives, RAM screens, both file orders and
the independent DLL panel. Medium saved 357,729 bytes and the DLL panel
saved 307,504. Serial RAM packing took about 0.3% longer. File timings
were mixed. All 100 file restores matched their inputs byte for byte.
R81 remains available at 43b11e4. The installed codec is unchanged.

## R90–95, choosing a longer match at the initial probe

**R95 adopted for density in Gen3.** The [mapped repeat probe](route-recent.inc)
checks whether a short recent match hides a 12-byte candidate at the
literal anchor. The eight-byte comparison also provides the short
match length. [Desktop tests](results/desktop-r90/README.md) saved
280,458 bytes on medium, 295,111 on DLLs and 99,663 on previously
unseen executables. File timings were mixed, including a 1.20% medium
pack cost and a 3.11% DLL restore cost. The 100 file comparisons,
the RAM screens and the scalar oracle passed. Keep the installed
codec unchanged. R88 is available at 809d391.

## R96–99, scanning mapped tiles without changing any packet

**R99 adopted for the Gen3 experiment.** The new [forward scan](route-operand.inc)
reduces the dependency between 64-byte groups. The mapped transform
including its digest took 15.01% less time on the isolated screen.
[Desktop results](results/desktop-r96/README.md) show a serial pack
time reduction of 1.01% on medium and 0.83% on 511 executables,
winning 28/28 pairs. Parallel and file times were mixed. Hard file
packing showed a small, unexplained increase in peak working set.
The private format, installed codec and inverse transform are unchanged.
R95 is available at ed42e32.

## R100, faster Gen3 initialization

**R100 adopted for the research DLL.** The [phrase transition table](route-transition.inc)
now expands common suffixes in place. All 196,608 states match R99.
On NL Desktop median warm DLL load fell from 1.212 to 0.693 ms.
Fresh CLI packing on a 512 KiB sample took 18.18 vs 19.00 ms.
Steady-state throughput varied, and the DLL grew by 1,536 bytes.
The [comparison](results/desktop-r100/README.md) also records the
deferred R101 histogram. The format and decoder stay unchanged.
The previous Gen3 source is available at 08d8b09.

## R102-107, sharing two recent-distance probes

**R107 adopted for density in Gen3.** One comparison now tests
the initial repeat and a [four-byte fallback](route-fallback.inc)
after both table misses. The [desktop study](results/desktop-r102/README.md)
reports 527,742 bytes saved on medium, 505,357 on DLLs, 143,118
on executables and 177,881 on a separate .NET native image stream.
Speed was mixed. Hard file packing cost 1.77% more over 16 pairs.
No format or installed app changes. R100 is available at dfeecb9.

## R108-113, scheduling packet reuse

**R112 adopted for standalone Gen3 file packing.** Assign the
heaviest jobs to the first available buffers. On the four standard
desktop panels paired median pack time fell 0.74-0.90% with identical
archives. Medium peak working set rose 3.61 MiB. DLL packing was
0.25% slower and a 3.27% unpack loss did not recur in isolation.
See the [measurements and safety checks](results/desktop-r108/README.md).
The format, decoder and installed app are unchanged. Restore R107
from 99e2c7f.

## R114-124, short copies and length coding

The [experiments](results/desktop-r114/README.md) saved up to 1,119,169
bytes on medium but made encoding slower. R124 changed private packet
semantics. None of these candidates are active.

## R125-127, vectorized command table construction

**R127 adopted for lower encoder cost.** Construct bit-reversed
intervals in groups of up to sixteen states and normalize counters
in AVX2 lanes. On NL Desktop all 36 single-worker pairs were faster
with identical packets. Process cycles fell on 31 of 40 parallel pairs.
Parallel elapsed time and CLI results varied by panel and run.
See the [measurements and exhaustive interval tests](results/desktop-r125/README.md).
The installed reader, Gen1 and Gen2 are unchanged. R112 is at fe4bead.

## R128-134, small archive handling

[The R128-131 histogram screen](results/desktop-r128/README.md) retained R127.
[R134](results/desktop-r132/README.md) is the small-archive research
candidate. Run its build.ps1 on the 4862299 Release objects to assemble a
separate CLI. It uses a new checked short DEFLATE packet and skips the DLL
for inputs below 128 KiB. On 80 independent validation files, one archive
per file, total bytes fell 68.68% and median paired pack and extract
times fell 0.922 and 2.079 ms. The four 610 MB streams retained their
encoded lengths and hashes. Medium 20-worker extraction was 1-2% slower
in both run orders. Production 1.1.78 remains R127 and cannot read the
new packet. Silesia remains open.

## R135-140, resident memory

**R140 with R137 adopted for Gen3 resident-memory research.** The
[study](results/desktop-r135/README.md) measures immutable borrowed input
and exclusive output separately and together. Both applied to the 610 MB
panels reduced median paired 20-worker compression times by 13.24-40.90%
and restoration times by 39.14-76.43%, retaining stream lengths and hashes.
One-worker medium compression lost 1.53%. R139 improved integrity checks,
but gains did not carry over consistently to real NTFS extractions.
Leave general file I/O and the released MSI unchanged.

## R141-143, overlapping NTFS file creation

**R143 adopted for Gen3 research extraction.** The [study](results/desktop-r141/README.md)
found that the last scatter alone took 192-198 ms in these mixed-size
archives. Reserve up to 1,024 exclusive delete-on-close handles after the
first verified output to a new local folder. Stop when the writer catches
up. R143 won all 16 paired 20-worker CLI comparisons with R134, cutting
median paired extraction time by 21.88-34.58% across the fixed sets.
All 32,000 files matched exactly. An independent layout showed a smaller
5.91% reduction in one pair. Process termination, corruption, conflict,
selection and boundary cases passed. The MSI remains unchanged.

## R144-149, direct packet placement

**R148 adopted for resident Gen3 compression research.** [NL Desktop tests](results/desktop-r144/README.md)
preserved every measured stream length and hash. Speculate only in private,
disjoint output memory and repair displaced packets from immutable input.
On 610 MB random input the paired median time reduction was 63.01% with
20 codec workers and 24.43% with one. Actual DEFLATE streams gained
10.46% in parallel but lost 3.49% with one worker. The separate R143
file reader, MSI and Silesia goal are unchanged.

## R150-156. Displacement, sparse packets and actual file paths

The [R150 displacement audit](results/desktop-r150/README.md) did not justify extending matches by coverage alone. [R151-154](results/desktop-r151/README.md) isolated fixed-start packet copies and split sparse commands. [R155-156](results/desktop-r155/README.md) measured the actual generations on disk, separated I/O costs from codec phases, and found no consistent end-to-end advantage from changing the sparse format. Keep that format isolated.

## R157-169. Populate reserved outputs before the last scatter

**R169 adopted for Gen3 file restoration research.** [NL Desktop trials](results/desktop-r157/README.md) reduced total wall time by 6.52% over 16 pairs with unchanged 1.1.80 archives. The median paired change in sampled peak was +7.51 MiB. Medium and random won all four pairs each. Hard won two and lost two. The candidate verifies a bounded preview against the sequential decoder before ordinary publication. Keep the shipping app unchanged.

## R170-181. Bound the writer cost on aligned NTFS restores

**R181 adopted for Gen3 restore research.** [Desktop diagnostics and pairs](results/desktop-r170/README.md)
show why a shorter sum of worker waits can leave elapsed time unchanged.
Avoid staging copies by using direct I/O only on eligible aligned large
file streams in new local NTFS destinations. R181 won 12/16 pairs over
R169 and reduced total restore time by 4.44%. Medium was inconclusive.
All 32,000 files matched. No codec, format or installer changes.

## R182-183. Include the first use of a restored file

[Desktop measurements](results/desktop-r182/README.md) found R181 faster
on the median restore but slower in all 20 pairs through the first full
200 MB read. Retain R169 as general reference. R183 keeps cached writes
and overlaps compressed packet reads. Its initial win did not repeat.
The 1.1.80 CLI took 2.45-2.72 times as long to repack freshly extracted
trees as to repeat the same work. All 24 archives matched byte-for-byte.
Measure first opens in native pack next. Shipping files remain unchanged.

## R184-192. Overlap input opens with native pack

**R192 adopted for Gen3 compression research.** [Measurements and reproduction](results/desktop-r184/README.md)
show 16/16 wins and 28.33% less total elapsed time packing freshly
extracted trees against 1.1.80, with byte-identical archives. Immediate
repeats saved 3.61% in sum with 9/16 wins. A separate Windows library
layout saved 3.30% on the first pack. The tradeoff is up to 1024 lookahead
slots and higher handle use. R169 remains the restore reference. No MSI change.

## R193-199. Reducing open handles during compression

**R199 adopted as the low-handle Gen3 research reference.** [Trials and reproduction](results/desktop-r193/README.md)
show a reduction in peak sampled handles from 1187 to 216 on freshly
restored trees, with 3.29% longer first pack and 0.30% longer immediate
repeat across 16 pairs. All 64 timed archives matched Release. Four
controlled source mutations between early close and reopen were rejected.
Keep R192 for speed and R169 for restore. Shipping files are unchanged.

## R200-211. Reading disjoint ranges of the same file

**R210 adopted for Gen3 parallel input research.** [Measurements and verification](results/desktop-r200/README.md)
show an 81.54% drop in peak handles vs R192 on the four standard panels.
Fresh pack was effectively tied (8/16 wins). Immediate repeat took 5.56%
less elapsed time with 19.46% more sampled CPU time. Against R199, R210
lost all four hard first packs but saved 7.80% across all repeats. Keep
the original controls. R211 remains experimental. No shipping changes.

## R212-219. Read an independent suffix during the preceding group

**R219 adopted for Gen3 input scheduling research.** [Timing and verification](results/desktop-r212/README.md)
show 3.94% less first-pack elapsed and 3.22% less repeat elapsed vs R210
over 16 pairs on the standard panels. With 505 trailing small Windows
libraries, repeat saved 9.13% in six wins but first pack took 2.74% longer.
The last input buffer can overlap the previous group by up to 32 MiB.
R210 remains the control. Shipping behavior and the codec are unchanged.

## R228-243. Match costs and concurrent resident groups

**R243 adopted for Gen3 resident compression research.** [Desktop evidence and reproduction](results/desktop-r228/README.md)
show 19.25%, 12.58% and 4.85% lower paired median time on easy,
medium and hard. Random took 2.78% longer. Peak working set increased
by up to 100.22 MiB on these panels. Stream bytes remained identical
and boundary checks passed. R219 remains the file scheduling reference.
The product, MSI and decoder are unchanged.

## R251-254. Select the archive writer after the first group

**R254 adopted for Gen3 high-output file scheduling research.** [Desktop timings and safety checks](results/desktop-r251/README.md)
show a 16.00% drop in total repeat time across the four standard panels.
Hard and random repeats won 8/8 pairs. First passes split 8/16 with a
2.47% reduction overall. Windows library repeats regressed 4.64%.
Keep R219 as the buffered control and R243 for resident input.
The product, MSI, decoder and compressed bytes are unchanged.

## R255-259. Look ahead for packed files after a compressible first group

**R257 adopted for Gen3 research on mixtures of large files.** [Desktop evidence and reproduction](results/desktop-r255/README.md)
cover 28 pairs per pass across seven layouts. Time fell 6.78% on the
first pass and 6.99% on the repeat. The four 1000-file standard panels
saved 0.38% first and took 1.02% longer on repeat. Keep R254 as the
general file control and R243 for resident input. No product changes.

## R260-277. Schedule large resident windows by estimated search work

**R277 adopted for Gen3 resident research.** [Desktop results and builders](results/desktop-r260/README.md)
compare R277 to R243 with the same Release encoder and decoder. The new
ranking and parallel plans apply at depth four with at least 20 workers.
At width 20, total compression time fell 1.86% across 60 final pairs.
The reverse library slice took 2.19% longer by paired median. All encoded
streams and restored bytes matched. Other workloads keep the R243 path.
R254 and R257 remain the file references. No product or MSI change.

## R278-297. Predict sparse changes in four-byte records

**R297 adopted for private Gen3 research.** [Desktop evidence and reproduction](results/desktop-r278/README.md)
cover three disjoint sets of decoded Windows wallpaper pixels. Compared
to R277, stream bytes fell 28.97% and summed pack time fell 23.56% at
20 workers. Restore time fell 2.95% in total but one set regressed.
Peak working set rose 40-46 MiB. All 14 non-photo controls retained
their stream fingerprints. The independent packet kind requires this
research reader. No product, MSI or installed archive format changes.

**R328 adopted for private Gen3 research.** [Desktop results and replay](results/desktop-r298/README.md)
cover reversible compaction of verified zero byte lanes, adaptive framing
and job ordering. On four Windows text and metadata panels at 20 workers
the complete stream shrank 7.04% versus R297 and summed compression and
restore times fell 7.83% and 7.54%. The 14 general controls kept the
same stream fingerprints. Frame boundaries can depend on worker count.
The new packet stays in the private research reader.

**R382 adopted for private Gen3 research.** [Paired desktop results and replay](results/desktop-r329/README.md)
cover sparse exceptions, forward expansion and queue sizing. Relative
to R328 the four Windows groups at 20 workers saved 2.33% in stream
size and 2.00% in summed pack time. Restore was effectively unchanged.
The 20-worker versus single-worker size gap narrowed 16.88%. All 23
general controls and the original Silesia tar kept their fingerprints.
Shrink modes 6 and 7 stay private to the research reader.

**R416 adopted for private Gen3 resident research.** [Paired desktop results and replay](results/desktop-r383/README.md)
cover reuse of the preceding group's index. On medium at 20 workers
the stream shrank 1.18% and restore time fell 7.62% across 18 pairs.
Pack time rose 1.24%. All 22 other controls retained their wire
fingerprints. The two new reference kinds require the private reader.

**R460 adopted for private Gen3 resident research.** [Paired desktop results and replay](results/desktop-r417/README.md)
cover parallel verification of repeat candidates in the first window.
At 20 workers the 23-input sum of mean pack times fell 3.24% against
R416 with identical compressed bytes. Restore was effectively flat.
Medium recovered its R416 pack cost against R382. Inverted medium
still took 0.59% longer to pack than R382. No file I/O change.

**R514 adopted for private Gen3 resident research.** [Desktop evidence and replay](results/desktop-r461/README.md)
cover three-group job scheduling. Mean pack time fell 11.64% on the
Silesia tar and 5.89% across the five active standard panels at 20
workers. The 23-input sum fell 1.64% with byte-identical streams.
Wallpaper pixels B lost 3.37%. The inverted medium and other 610 MB
inputs keep R460 scheduling. No change to file I/O or the decoder.

**R557 adopted for private Gen3 resident research on R514.**
[Desktop evidence and replay](results/desktop-r525/README.md) cover adaptive
four-byte prediction, split masks and two- or three-bit residuals. Three
decoded wallpaper sets shrank 13.26% in aggregate. Summed pack and restore
time fell 4.43% and 4.63% at 20 workers. The 12 general controls kept their
stream sizes and fingerprints. New kind 17 is private. No shipping changes.

**R604 adopted for private Gen3 resident research on R557.**
[Desktop evidence and replay](results/desktop-r558/README.md) cover the
backend transform for tables of three 32-bit words. Eleven of 30 groups
shrank, saving 10,087,860 bytes in total. The others kept their stream
fingerprints. Pack time fell 0.32% and restore time rose 0.58% across
the 30 groups at 20 workers. Keep the R557 stream headers and build
the private backend with R604.patch. Marker 130 requires the research
reader. The shipping app and disk scheduler are unchanged.

**R650 adopted for private Gen3 resident research on R604.**
[Decoder boundary checks and probe experiments](results/desktop-r632/README.md)
cover the existing plain packet emitted by the direct DLL below 4096 bytes.
All 4095 lengths passed with four patterns. Twelve resident workloads kept
byte-identical streams. R649 dense search remains experimental. Build with
the R650 backend.py and the same R557 stream headers. No shipping changes.

**R663 adopted for private Gen3 resident research on R650.**
[Desktop evidence and replay](results/desktop-r651/README.md) cover the
bounded multi-group restore queue and verified cross-group dependencies.
The same 30 streams restored in 20.69% less time at 20 workers. The 21
inputs above 80 MiB won all 168 measured pairs. Use the R663 reference
headers with the R650 backend. No changes to encoding, file I/O or MSI.

**R687 adopted for private Gen3 resident research on R663.**
[Desktop evidence and replay](results/desktop-r664/README.md) cover sharing
linked-frame checks among workers. At 20 workers time fell 1.68% across
30 resident inputs, with the largest gains on long dependency chains.
Use R687 reference headers with the R650 backend. The wire format, disk
path and installer are unchanged.

**R725 adopted for private Gen3 resident research on R687.**
[Desktop evidence and replay](results/desktop-r688/README.md) cover ranking
dependent jobs by remaining work and chain length. Across 38 resident
inputs at 20 workers restoration time fell 1.75%. The 14 ranked inputs
saved 3.48%. WinSxS executables remain a weak point. R725 headers use
the R650 backend. No encoder, disk path or installer change.

**R811 adopted for private Gen3 resident research on R725.**
[Desktop evidence and replay](results/desktop-r784/README.md) cover
nonoverlapping match copies and parallel execution in batches of 32
commands. Repeated restoration fell 1.97% on 31 inputs at 20 workers
and 3.32% on 12 inputs at one worker. Repacking before each restore
saved 0.75% on restore with identical archives and no clear encoder
gain. Use grouped.py for stream headers and backend.py for the DLL.
The disk path, generation directories and installer are unchanged.
