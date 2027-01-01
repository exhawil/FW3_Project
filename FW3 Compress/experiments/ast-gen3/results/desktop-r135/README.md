# Gen3 R135-R140. Separating packet staging and output ownership

Research build on top of R134 (12ff077). NL Desktop, 20 logical workers or one. The four 610,000,000-byte inputs use the frozen 1,000-file sets, ordered by path for in-memory tests. No Silesia tuning. The packaged 1.1.78 application is unchanged.

## R135, R136, R137

R134 uses a stream abstraction even when a complete input archive and a disjoint private output allocation already exist in RAM. The stream copies every packet into temporary storage, decodes a group, and launches an asynchronous writer that copies up to 80 MiB again. Every new group waits for the corresponding part of the previous output buffer to become reusable.

* R135 borrows an immutable contiguous view of the group's packet bytes. Only headers and tables are copied. The read-only span cannot be passed into the alignment mover.
* R136 reserves an exclusive contiguous part of the final destination for each group. Decode directly into it. References still wait for their sources. Aliases still copy after the worker barrier. There is no previous writer or reuse fence.
* R137 combines both. The output belongs to the caller and must remain unpublished until successful return. The whole input must be immutable through completion. Overlap and any size mismatch fail. A failed call may leave partial private output. This interface has no direct access to a mutable file mapping.

### Factorial screen, D271

[Same process and same packets](ram.csv). Four measured rotations after warming every path. The timing includes stream validation, dispatch, decoding and all copies inside the call. It excludes allocating the supplied output and filling it before each trial. A full byte comparison and an immutable-input hash check follow every call. All 160 calls passed. The reference arm uses the shared instrument-free candidate driver with both shortcuts disabled. It includes the new representation of job inputs.

| 20 workers | Staged ms | R135 ms | R136 ms | R137 ms |
| --- | ---: | ---: | ---: | ---: |
| Easy | 110.50 | 94.20 | 43.86 | 34.76 |
| Medium | 120.38 | 105.29 | 92.52 | 63.78 |
| Hard | 84.89 | 57.87 | 68.11 | 27.38 |
| Random | 75.63 | 48.86 | 55.97 | 18.01 |

The larger effect on easy data was removing output staging. Input staging mattered most on random data. There is no direct evidence that the two extra packet-kind comparisons explained the smaller slowdown seen in R134. Both compared paths use the same checks here.

### Independent binaries, D273

[Original R134 vs R137](compare.csv). Warm once per process, three measured rounds, order ABBA. The percentages are median paired changes in time, separate from the medians in ms. Every one of the 128 full round trips matched the input byte for byte. The encoded lengths and hashes matched. The candidate won all 48 timed decode pairs. This includes all stream framing and excludes the catalog and file I/O.

| Panel | 1 worker R134 / R137 ms | Change | 20 workers R134 / R137 ms | Change |
| --- | ---: | ---: | ---: | ---: |
| Easy | 221.23 / 198.50 | -10.32% | 61.29 / 26.11 | -58.01% |
| Medium | 518.94 / 485.91 | -6.96% | 101.69 / 59.10 | -41.63% |
| Hard | 134.60 / 75.60 | -44.02% | 86.80 / 28.01 | -67.45% |
| Random | 116.95 / 36.20 | -69.07% | 88.14 / 17.79 | -80.04% |

Encode times varied from -3.54% to +4.43% at 20 workers, with the slower result on medium. R137 does not attempt to speed up compression.

## R138 and R139, disk input

A Windows file is not resident immutable memory. Keep ordinary checked reads with an exclusive read handle against writers. R138 reads all the compressed packets of a group into one contiguous allocation before lending each job a slice. R139 splits the request into up to four independent ranges on an overlapped handle when enough bytes and workers are available. Each range owns an event, all workers join before decoding or throwing. Both retain the original per-file publication and conflict paths.

D272 measured [CLI integrity checks](read.csv) on freshly created archives with warm filesystem cache. Six measured rotations per set after one warmup. This includes starting the process, reading the archive and verifying every restored byte via the codec. It does not create output files.

| Panel | R134 ms | R138 ms | R139 ms | R139 paired | Peak working set R134 / R139 MiB |
| --- | ---: | ---: | ---: | ---: | ---: |
| Easy | 63.07 | 62.64 | 61.41 | -2.86% | 132.5 / 128.5 |
| Medium | 138.75 | 132.13 | 113.42 | -17.50% | 158.6 / 155.1 |
| Hard | 174.38 | 161.81 | 110.85 | -37.27% | 209.1 / 194.6 |
| Random | 162.31 | 159.30 | 103.92 | -35.18% | 193.3 / 195.5 |

D275 measured [actual NTFS extraction](extract.csv) with four alternating pairs per set. Each process wrote into a new destination. After the clock stopped, match.exe compared all files, paths, lengths, bytes and last-write times. All 32,000 files matched, followed by cleanup outside timing. The peak figures are medians of sampled peak working sets, queried every 5 ms. They include application and codec memory.

| Panel | R134 ms | R139 ms | R139 paired | Wins | Peak working set R134 / R139 MiB |
| --- | ---: | ---: | ---: | ---: | ---: |
| Easy | 407.22 | 415.86 | +3.30% | 1/4 | 152.4 / 148.5 |
| Medium | 414.89 | 413.54 | -0.34% | 2/4 | 179.8 / 171.7 |
| Hard | 432.66 | 433.13 | +0.60% | 2/4 | 229.2 / 211.4 |
| Random | 432.41 | 426.91 | -1.26% | 3/4 | 213.1 / 212.0 |

Do not enable R139 for general extraction. Its gains on integrity checks are obscured by output costs on this dataset. This is an inference from the different measurements. Isolate file creation, buffered writes, finalization and directory handling next. Do not infer a device bandwidth limit from these warm runs.

### Validation

The original D274 test expected two adjacent one-byte spans to overlap. They were disjoint and the successful decode was correct. D275 tests adjacency as a success and rejects true overlap. A guard page immediately follows the immutable source, with an inaccessible page after the destination. Tested 1/20 workers including empty input, small packets, 4 MiB frame boundaries, aliases and an 80 MiB group boundary. D275 passed 64 valid restores, encountered 40 aliases and rejected 4,848 malformed and overlapping inputs. D276 adds read-only source compression into exact-fit and one-byte-short outputs. It passed 64 restores, encountered 40 aliases and rejected 4,910 negative cases. These checks do not prove all possible invalid archives safe.

## R140. Immutable input on compression

In RAM the entire source already exists. Borrow group slices through the same read-only provider. Instantiate the batch planner with const bytes and never attach a disposable span to the resulting jobs. A writable source transform is still available for exclusive disk staging. Here, residual gathering can instead cost an extra memory pass. Compression requires a disjoint caller-owned output span and still copies variable-sized packets into it.

D276 [independent binaries](encode.csv), R134 vs R140 with R137 decoding. Same rotation and accounting as D273. All 128 restores passed byte-for-byte and the control and candidate streams had identical lengths and hashes in every group. All 24 timed parallel compression pairs and all 48 timed decode pairs favored the candidate. Negative is faster. Changes are median paired time deltas.

| Panel | 1 worker pack ms | Change | 20 worker pack ms | Change | 20 worker unpack ms | Change |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Easy | 499.99 / 481.38 | -2.76% | 76.74 / 45.49 | -40.90% | 60.12 / 25.00 | -58.81% |
| Medium | 1304.35 / 1322.48 | +1.53% | 166.17 / 143.02 | -13.24% | 97.07 / 62.14 | -39.14% |
| Hard | 209.07 / 186.34 | -10.92% | 95.52 / 64.95 | -31.36% | 84.81 / 27.68 | -67.19% |
| Random | 114.17 / 86.81 | -23.84% | 81.42 / 47.76 | -40.77% | 76.28 / 18.05 | -76.43% |

**Adopt R140 with R137 for resident-memory research.** Retain the original stream fallback for generic I/O. One-worker medium compression regressed in five of six pairs. Test selective ownership for just the transformed regions before changing the read-only path further. No disk throughput claim follows from D276. Neither D273 nor D276 measures peak process memory. The caller must already have space for the entire input and output.

## Reproduction

Start with the R134 source and 1.1.78 Release objects per [the previous study](../desktop-r132/README.md). Run build-all.ps1 -Scratch <new absolute directory> with the x64 Visual Studio 2022 tools. All experiments reuse the exact FW3Ast.dll from Release alongside the binaries. None modifies the production build. The [inventory](inventory.txt) records SHA-256 of each transferred executable and its .text. A clean build reproduced the code hashes of every final executable. The failed D274 test is historical.

Use a separate directory for each run beside the existing AST948Bench1231/Baseline directory on NL Desktop.

* D271 uses test/resident.exe and run.cmd. Run summarize.py on ram.csv.
* D272 uses v134, v138, v139 variant.exe as test134.exe, test138.exe, test139.exe. Run disk-test.ps1 -Result <newly created results folder>. Use disk-report.py on disk.csv.
* D273 uses mem134.exe and mem137.exe with compare.cmd, then compare.py on the resulting ram.csv.
* D275 uses test/safety.exe, match.exe and the same test134.exe and test139.exe. Run safety.exe then extract.ps1 -Result <newly created results folder> and disk-report.py on disk.csv.
* D276 uses v140/encode-check.exe plus mem134.exe and mem140.exe. Run encode-check.exe then encode.cmd and encode-report.py on ram.csv.

The in-memory API lives in resident.hpp and encode.hpp. Use the generated private stream headers, rather than introducing new parameters into the R127 desktop app. The CLI file variants remain experimental. No change to the frozen Silesia goal.
