# Gen3 R228-243. Reusing idle workers across groups

R243 adopted for resident-input research only. R219 remains the file scheduling reference. Product, MSI, Gen1, Gen2, archive format, packet codec and restore path are unchanged. Base 853e4d6.

## Scope

NL Desktop, Core Ultra 7 265K. The four 610,000,000-byte panels each concatenate 1,000 files in numeric order. Disk access, allocations for the input, final output and verification buffers, pool creation, comparison and validation hashes are outside timing. Timed pack includes classification, all stream and packet metadata, group planning, link discovery, private packet allocation, compression, checksums, publishing to the contiguous destination and temporary storage teardown. It excludes the application file catalog. Restore uses the existing resident reader. One warm run per arm precedes rotating trials. Peak process working set includes the harness. Twenty codec workers plus existing or new asynchronous planning tasks can execute concurrently. Single-worker runs pin the main thread to logical CPU 0. No UI or extra user choice.

## R228. Locate work in the codec

D377 uses the Release DLL with timed route calls. D378 rebuilds it with ROUTE_METER. Per-lane elapsed spans include stalls and sum across lanes. Parallel spans can exceed wall time. The three major phase columns below divide each phase's median accumulated span by the sum of the three route medians in D378, excluding classification. D377 and D378 produced identical stream fingerprints. The internal timers are diagnostic. Two measured rounds per configuration.

| Panel | Workers | D377 pack ms | Restore ms | Match finder | Commands | Literal compaction |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Easy | 1 | 395.84 | 166.19 | 71.64% | 14.04% | 6.54% |
| Easy | 20 | 49.76 | 26.40 | 68.99% | 12.36% | 6.37% |
| Medium | 1 | 1058.86 | 401.85 | 66.21% | 9.95% | 16.41% |
| Medium | 20 | 130.46 | 60.10 | 63.14% | 8.05% | 13.11% |
| Hard | 1 | 188.37 | 64.86 | 17.75% | 0.08% | 0.44% |
| Hard | 20 | 59.67 | 28.42 | 15.66% | 0.05% | 0.24% |

All 157 medium jobs used profile 74. Existing links removed 24,296,350 bytes before those calls. On hard, 134 of 159 jobs used sparse profile 42, outside the DLL. On random every job used profile 42. Timing command emission and literal coding separately from their parents would double count nested spans.

## R229-238. Match experiments

D379 and D383 each compare five template instantiations with control 0 on medium, three pairs per width. A positive time saving is faster. Changes are against each screen's own control. Decoder for both screens is the Release DLL. All measurements include restore and full byte verification.

| Trial | Main change | Bytes saved | Pack 1 | Pack 20 |
| --- | --- | ---: | ---: | ---: |
| R229 | Fuse tag misses with both recent tests | 0 | -1.52% | 0.38% |
| R230 | Extend backward by leading zeros of a bounded 64-bit XOR | 0 | 0.88% | 3.66% |
| R231 | Omit first table writes on a long recent match | -137641 | 0.49% | -1.83% |
| R232 | Probe prior stride at +1 on an initial miss | 34285 | -0.37% | 0.04% |
| R233 | Combine R229 and R232 | 34285 | -1.82% | -0.04% |
| R234 | +4 quartet only if +5 cannot match | 113188 | -0.39% | -1.21% |
| R235 | Allow extension on all +4 hits | 12958 | 0.46% | 1.65% |
| R236 | R234 plus an isolated +3 quartet | 191009 | -0.25% | 0.49% |
| R237 | R235 plus an isolated +3 quartet | 85543 | 0.02% | 1.53% |
| R238 | Isolated +3 quartet alone | 72573 | 0.20% | 1.59% |

D380 reversed R230. D381 compared a clean separate R230 DLL to Release. Serial won all six pairs by a median 1.21%, parallel lost four by a median 2.46%. D382 on drivers and managed code did not recover the parallel gain. D383 uses the mismatch already loaded for the recent distance in ordinary and mapped blocks. The earlier [D196 observations](../desktop-r102/shadow/counts-02-medium.csv) distinguish a +4 hit with a +5 miss from matches visible at the next probe. Accepting every +4 hit lost most of the size benefit. Keep R236 isolated for further validation. No new match variant adopted.

## R239-243. Schedule independent work in larger windows

D384 keeps each 80 MiB group's own boundaries, job order in the stream, aliases, link references and integrity chain. Planning of the next window overlaps encoding. Each cohort is scanned inside its own group. The codec pool receives one queue of already prepared jobs across two, three or four groups. A completed window is placed in order using disjoint reserved ranges. This also changes planning concurrency, buffering and direct placement. The experiment measures their combined effect.

Four groups reduced median paired time on easy by 24.98% and medium by 12.37%, but lost 41.75% on random. Two groups did best on hard. R242 samples 32 evenly distributed 4 MiB spans with the existing spread statistic. A uniformly sparse sample retains direct placement on the existing path. Mixed inputs with fewer than 16 dense votes use two groups. Other eligible inputs use up to four. D385 on drivers lost all six pairs with only 158,524,048 input bytes, while three other sets improved. D386 confirmed the panel gains. R243 requires at least two complete groups and eight workers before sampling. Real-file panels were separate from initial development. They influenced the final cutoff and are not blind validation.

## R243. Final paired results

[D387](D387/run.cmd) reverses the panel order. [D389](D389/run.cmd) adds ten pairs for hard and random. Times below are separate medians, savings are medians of 100 times one minus the time ratio for each pair. The groups column is zero for the existing path. Every full encoded stream was compared byte for byte across the arms and every restored byte checked against its original. Stream size and fingerprint were unchanged in all pairs. No decoder speedup claimed.

| Panel | Groups | Stream bytes | Original ms | R243 ms | Savings | Wins |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Easy | 4 | 50816646 | 47.08 | 38.01 | 19.25% | 6/6 |
| Medium | 4 | 220895009 | 131.65 | 114.77 | 12.58% | 6/6 |
| Hard | 2 | 591907956 | 59.69 | 56.86 | 4.85% | 16/16 |
| Random | 0 | 610003624 | 19.66 | 20.14 | -2.78% | 5/16 |
| Drivers | 0 | 58796737 | 35.72 | 35.48 | -0.10% | 3/6 |
| System libraries | 4 | 90616051 | 65.86 | 55.64 | 15.91% | 6/6 |
| .NET native images | 4 | 81435350 | 56.17 | 47.32 | 16.79% | 6/6 |
| System programs | 3 | 80838017 | 46.65 | 41.10 | 11.93% | 6/6 |

The random fallback still pays for selection and elapsed times vary. Attribution of the full difference to selection is unproven. D388 uses a new process per arm without a saved reference buffer. Peak working sets in MiB were 1976.22 to 2007.96, 2170.95 to 2271.17, 2065.39 to 2162.21, and 1943.80 to 1943.80 respectively. Peak increases are input dependent. Worst-case packet storage is bounded by four times 48 allocations of 4.5 MiB plus headers. Do not allocate that budget blindly in the application. For the file path, examine a smaller rolling queue that can overlap actual reads and reclaim packet storage at publication.

[D388 verification](D388/checks.csv) covers 20 combinations of worker counts 7, 8, 20 and 32 with sizes 160 MiB minus one, exactly 160 MiB, plus one, 240 MiB plus one and 320 MiB plus 131071. Check duplicate job reuse, charge totals, source preservation, identical streams, byte-exact recovery, rejection of a modified end tag and undersized output. Real medium verifies links across jobs within each group.

## Reproduce

Run python report.py with assertions enabled to audit the retained tables, or pass a D-number without the D to print its paired measurements, e.g. python report.py 383. Input bytes and original binaries are excluded. The Release dependency hashes and exact command lines are in each numbered folder. For new runs, create fresh scratch folders. The .ps1 files beside each C++ driver build that driver with MSVC against the Release dependencies. Use build.ps1 for bench.cpp. Use dll.ps1 with scratch, LLVM bin and vcvars64.bat paths for D378. For D379/380, D381/382 and D383 add /DGEN3_TRIAL and variants.py, clean.py and quartet.py respectively. Use the DLL names from the manifests. The independent decoder in the screens is release.dll. For clean paired runs the candidate is trial.dll. D384 uses window.cpp, D385-386 adaptive.cpp, D387-389 resident.cpp and D388 also safety.cpp. Each run.cmd expects adjacent binaries and the standard corpus at ../AST948Bench1231/Baseline. Windows file panels depend on the host's own files. The CSV source column identifies the concatenated bytes.
