# AST Gen3 R651-663. Restoring several resident groups together

**Adopt R663 for private resident research on R650 (d71a799).** Apply [R663.patch](R663.patch) with [reference.py](reference.py). Use the R650 research DLL. No changes to the encoder, on-wire bytes, markers, disk path, installation or generation source directories.

## Desktop result

NL Desktop, Core Ultra 7 265K, Windows x64. D640 alternates the order within each pair after one warmup per arm. Both arms restore the exact same resident archive. Time includes queue construction, dependencies, copying, built-in checks, barriers and alias expansion. Excluded are file I/O, loading, compression, process and pool startup, clearing the output, and independent byte comparison. No disk or zstd speed claim follows from this test.

| Input | R650 ms | R663 ms | Time saved |
| --- | ---: | ---: | ---: |
| Silesia tar | 16.415 | 11.086 | 32.47% |
| Easy 610 MB | 29.495 | 21.247 | 27.97% |
| Medium 610 MB | 53.490 | 42.536 | 20.48% |
| Hard 610 MB | 27.428 | 25.914 | 5.52% |
| Random 610 MB | 17.781 | 16.712 | 6.01% |
| System libraries | 26.898 | 17.679 | 34.27% |
| Fonts | 16.727 | 12.038 | 28.03% |
| Managed | 20.492 | 15.074 | 26.44% |

Table cells are medians of eight measured restores per input at 20 workers. For aggregates sum each input's arithmetic mean, then take the ratio. Across all 30 inputs (6525659372 bytes before packing, 2641301884 encoded), time fell from 451.483 to 358.065 ms, down 20.69% with 205 wins out of 240 pairs. The 21 inputs above 80 MiB fell from 435.035 to 341.525 ms, down 21.49% with 168/168 wins. On the nine shorter controls the optimization was disabled. Their sum rose from 16.448 to 16.540 ms. The largest percentage loss on those controls was ADMX at 1.017 to 1.155 ms. The 22 inputs outside the eight used for development gave a 19.28% aggregate saving. They have been used in earlier research. Some groups may share source files.

D641 at eight workers on the original eight groups fell from 268.070 to 230.551 ms (-14.00%, 39/40). D642 uses independent processes and separately compiled R650 and R663 executables. Six groups at 20 workers fell from 170.173 to 134.346 ms (-21.05%). One worker uses the ordinary path and rose 0.62% in this three-iteration check. Peak process working sets at 20 workers ranged from a 1.35 MiB decrease on medium to an 11.96 MiB increase on libraries. Peaks include the entire process with both pools and resident buffers. One process per arm is a coarse check only.

D644 first assembled two further inputs after fixing the candidate. Framework64 DLLs and DriverStore package SYS files, sorted and deduplicated by fingerprint within each set, total 545547264 raw bytes. Some binaries may also exist in earlier inputs. Aggregate savings were 34.25% at 20 workers (12/12), 17.59% at eight (12/12) and 0.52% at two (6/12). No reliable gain at two workers.

## Implementation and experiments

* The original resident reader finishes every 80 MiB group before scheduling the next one. D635 tests depth 2, 3, 4, 5 and 8 (R651-655) with a drain before any previous-group dependency. Time fell 11.83%, 14.81%, 18.18%, 17.55% and 20.41% respectively on the eight development groups. D636 traces the control and depth 8. Medium still needed three dispatches.
* R656 in D637 builds completion dependencies instead of draining for every previous-group reference. D638 compares depth 8 with six additional ranking policies (R657-662), control 0, existing rank 8, and conservative drain 9. Arm 8 had the best aggregate restore time, 118.892 ms against 122.769 for arm 9. Retain the prior ranking policy. The trial dispatchers stay in research generators.
* R663 automatically queues up to eight groups for multiworker borrowed input with a private reserved destination above 80 MiB. At most 384 job descriptors are live. No extra input or output payload copy is needed. Each original group keeps its signature, local alias indices and cohort boundaries. Same-group links remain confined to their original cohort. Each prior span registers every intersecting parent. The last arriving worker splices bytes and verifies the completed frame. All prerequisites precede the child in input order. Alias copies run after their source jobs. Drain before reading an aliased previous group. A reference across the queue boundary uses the already finished preceding group.
* D645 separately traces R663. For each dispatch measure the time from each worker's final job return to dispatch completion, counting an idle worker from dispatch start. Average across 20 workers, then sum over dispatches. This includes synchronization and scheduling overhead. Over five rounds the mean fell from 5.399 to 0.904 ms on Silesia, 20.535 to 7.107 on medium, 12.331 to 2.189 on libraries and 7.329 to 0.597 on hard. Concurrent per-job elapsed time also grew on some inputs. The trace supports reduced waiting. It cannot separate cache, CPU scheduling or memory bandwidth effects.
* Medium ended all five candidate runs on job 1 or 2, both Bundle frames started within 0.06 ms. These spans include recursive completion of dependent jobs. Next measure residual decode, dependent copies and hash checks separately before attempting to redistribute the last-arrival work.

## Correctness and replay

Every timed restore checks the complete output against the input and rechecks the archive and original fingerprints. 1590 uninstrumented harness calls include warmups and screening prototypes. Pack time is one initial encoding repeated as context in every row. D636 and D645 are additional traces excluded from the timing results. The final streams match prior R604 fingerprints where historical rows exist. D639 tests crossing parent boundaries, repeated parent references, local links, aliases, failure recovery and malformed links including cross-cohort grabs with resealed headers. 32 exact restores and 112 expected failures at widths 1, 2, 8 and 20. D643 stresses 161 frames in nine groups, including a chain across the eight-group limit. Eight full byte comparisons and 32 expected truncation failures with protected end pages. These finite checks cannot prove all possible interleavings safe.

Run python -B report.py beside the existing historical folders. Each named executable has a same-named Python generator and PowerShell build script. Pass the same fresh absolute scratch directory to both. Use the R650 toolchain and build the DLL with dll.ps1 and prior.py. Put the DLL and a copy as release.dll next to each driver. Use the D-number command files to reproduce the desktop invocation with new output paths next to the standard corpus. All twelve reference headers matched the measured auto, guard and final builds byte for byte. D642 legacy.exe uses the previous headers and final.exe replays the patch. The recorded inventory contains the staged hashes before text normalization. No executable or input corpus is included.
