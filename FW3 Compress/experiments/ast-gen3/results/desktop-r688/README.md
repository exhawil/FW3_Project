# AST Gen3 R688-725. Dependency-aware resident restoration

**Adopt R725 for private Gen3 resident research on R687 (328dd83).** Apply [R725.patch](R725.patch) with [reference.py](reference.py). Keep the R650 backend. Only schedule.hpp changes. The encoder, stream layout, file path, generation directories, installation and MSI stay unchanged.

## Desktop findings

NL Desktop, Core Ultra 7 265K, 20 workers, Windows x64. D670 alternates the two readers for eight pairs after one warmup each on the same resident stream. Time includes planning, restoring, validation, synchronization and copying. It excludes loading, disk I/O, process and pool startup, clearing output and independent comparison. Pack is a single measurement repeated in each row. Individual times below are medians. Aggregates sum each input's arithmetic mean and then take a ratio.

| D670 input | R687 ms | R725 ms | Time saved | Wins |
| --- | ---: | ---: | ---: | ---: |
| Medium 610 MB | 40.073 | 39.366 | 1.76% | 6/8 |
| Driver repository | 18.466 | 17.211 | 6.80% | 8/8 |
| System libraries | 17.612 | 16.871 | 4.21% | 8/8 |
| Managed | 15.085 | 14.426 | 4.37% | 6/8 |
| WinSxS x86 DLLs | 13.796 | 11.488 | 16.73% | 8/8 |
| Large System32 DLLs | 10.259 | 8.939 | 12.87% | 8/8 |
| Programs | 12.830 | 13.020 | -1.48% | 3/8 |

* D670 on the 30 recurring inputs fell from 353.509 to 345.326 ms (2.31%, 144/240). The eleven ranked inputs saved 4.24%, 72/88 wins. The 24 outside development saved 1.93%. Source and encoded fingerprints matched D651. Timing variation includes a 22.31% slowdown on ADMX (1.023 to 1.251 ms median) where ranking never ran.
* D673 assembled three additional executable and DLL sets from WinSxS, SystemApps and SysWOW64 after freezing the rule. Their sum rose 1.36% over ten pairs. D678 reversed the order over 16 pairs and took 0.45% longer. WinSxS executables consistently regressed (3.33% then 1.68% by medians). Investigate that workload next. D677 on five earlier supplementary inputs saved 0.84%. Only the package drivers used ranking in that group. All eight additional inputs together saved just 0.06%.
* Combining D670, D673 and D677 once per input gives 8,457,329,098 original and 3,333,082,329 encoded bytes. Restoration fell from 470.903 to 462.650 ms (1.75%, 188/320). The 14 ranked inputs saved 3.48% (88/118), the 24 others took 0.08% longer. Some Windows files may recur across groups. Time variation on controls is not a gain from ranking.
* D672 on six groups at eight workers saved 3.76% (31/36). At two workers it saved 0.45% (24/36). D675 compared separate builds of R687 and R725, alternating process order across these groups. At 20 workers four measured restores per build saved 3.94% (116.708 to 112.114 ms). At one worker the new path is disabled and time fell 0.45%. Peak working set differences at 20 workers ranged from -10.29 to +6.60 MiB. These peaks cover one process per arm, both pools and all resident buffers.
* D676 vs D660 showed the mean interval from first to last worker exit falling from 6.04 to 2.17 ms on repository and 4.03 to 1.86 ms on medium. Aggregate copy work rose from 2.89 to 5.14 worker-ms on repository and from 8.83 to 11.17 on medium. The benefit is consistent with better overlap. These separate instrumented runs cannot isolate cache and CPU effects.

## Why change the queue

R688 D660 measured residual decode, splices, checks and time each worker finished on R687. Five trials per input after warmup. On medium the most heavily loaded copier spent 6.14 ms of a 41.04 ms average dispatch copying, but the worker that finished last spent only 0.49 ms copying. All copies finished before the first worker exhausted its queue. On repository, 2.09 worker-ms of copies remained after the first worker exited. That quantity is summed across threads and cannot be subtracted from elapsed time.

* R689-694 D661 handed leaf copies or checks to helpers. Best of six arms saved just 0.63% on the six development inputs. R695-700 D662 allowed consumers of an untouched residual region to run before the parent completed other splices. Best saving 1.61%. R701-706 D663 delayed late checks until a new parallel dispatch. Best 0.36%. Do not retain these paths.
* R707-712 D664 tried scheduling by expected command density and the longest path through dependent frames. D665 and D666 revealed that the prototype missed private wide literals. Both medium estimates fell back on all 157 frames. The apparent 2.85% gain was not evidence for counting commands. D666 uses error numbers for diagnostics only.
* R713-718 D667-668 read private wide literal descriptors and sample one or four blocks. This is an approximate hint, not a reference parser. On medium 89 of 157 frames gave a nonzero estimate in the four-block sample. Its correlation with median residual decode time in D660 was 0.168 vs 0.555 for wire bytes. Best observed saving 2.35%, with consistent losses on Silesia. Discard both parsers.
* R719-724 D669 vary the weights on remaining output, wire length, transforms and chain length on the four transform-heavy development inputs. Arm 5 saved 5.32% (27/28). Freeze this rule before the wider tests. No coefficient is fitted to a file name. The mapped wrapper fraction gates the whole queue and does not directly weight an individual job.
* R725 visits the already checked dependency graph in reverse input order. Every parent has a smaller index than its children. Its height is the maximum child height plus one, or zero for leaves. The score adds output size, residual size, encoded size and one frame per level. Stable sort only for linked joined queues without Shrink and with at least one quarter mapped wrappers. Two fixed arrays of 384 size_t values add 6 KiB of stack on x64. No copied payload or persistent model. The hint reads only a bounded byte and does not select a decoder or remove any integrity check.

## Correctness and reproduction

Run python -B report.py with the historical result directories present. It checks 2,674 uninstrumented harness calls including warmups and screening variants, measurements, rotations and fingerprints. Every ordinary restore including warmups compares the complete output with the input and rechecks both source and wire fingerprints. The first diagnostic census in D665 is intentionally retained alongside D666 failure codes and the private-format experiment D668. D660 and D676 are diagnostic traces, not timed evidence for adoption.

D671 flips the transform hint at eight offsets on each of four real inputs. The instrumented candidate actually ranked the queue on all 32 damaged attempts and rejected them. All 36 clean calls including immediate reuse after each failure restored identical bytes. D674 uses the uninstrumented final headers and protected memory boundaries. It passed 40 byte comparisons and rejected 176 damaged or truncated streams across aliases, repeated edges, local and cross-group dependencies and a 161-frame chain. These synthetic cases exercise fallback and validation. They do not require the mapped-wrapper gate to open.

Use prior.py and dll.ps1 to rebuild the R650 backend. For each executable run the same-named Python generator and PowerShell builder with the same fresh absolute scratch directory. The D-number command files assume the usual relative location of the desktop input files and an empty result path. Copy the backend to FW3Ast.dll and release.dll beside each driver. Inventory records staged hashes before normalizing text line endings. The switch and rank counter are confined to comparison drivers. All twelve reference headers matched the selected candidate, standalone final, guard and chain builds byte for byte. No executables or corpus files are stored here.
