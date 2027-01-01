# AST Gen3 R461-524. Estimating the work left in a short resident queue

**R514 adopted for private resident research on R460** (3e9c4d8). The [patch](R514.patch) changes only schedule.hpp and window.hpp. No shipping, MSI, generation tree, disk scheduler, format or decoder change. R515-524 are experiments only.

## Finding

The five-window weight function sometimes leaves a full-size job until the very end. The existing four-group ranker also underestimated one job in inverted medium. In D561, job 70 in the first inverted window had a rank of 0.99 times its size and was dispatched last out of 86. It took a median 9.54 ms and 8.74 cycles/byte. Merely adjusting that exceptional case did not yield a reproducible gain. The more consistent problem was in queues consisting of three dense groups. In the R460 Silesia trace one late job took 14.31 ms. In a separate paired trace it finished last in all six control rounds.

Use the existing eight 128-byte samples to estimate repetition. Each sample maps its 32 words to 64 bins. Sum collisions over the eight samples as d. For an n-byte job assign n*(320-d). This preserves a minimum cost for large blocks. When a majority scores below 160*n, add eight times the original five-window weight to separate expensive outliers. Keep the previous rule below 128 bytes for the base estimate. The maximum combined score fits 32 bits for 4 MiB frames. The stable descending queue changes dispatch order only. R514 is automatic for depth three in windowPack except the existing heavy path. The internal compactRank switch exists for the control run. No user choices.

## Paired results

NL Desktop, Core Ultra 7 265K, Windows x64 AVX2. Identical Release backend for both arms, separate copy for restoration. Resident data. Times include planning, encoding, framing and publication or complete resident decoding. File access, test buffer setup, initial pool construction, result prefill, byte comparison and input integrity checks are outside the timers. One warm pair discarded per input and process. D571 and D574 use the same compact.exe, opposite starting arms and reversed active input order. Arm 0 is R460 behavior, arm 1 R514. All measured pairs count.

| Input | R460 pack ms | R514 pack ms | Time saved | Wins / 16 | R460 restore ms | R514 restore ms |
|---|---:|---:|---:|---:|---:|---:|
| Silesia tar | 41.454 | 36.628 | 11.64% | 16 | 13.903 | 14.169 |
| Programs | 38.867 | 37.566 | 3.35% | 13 | 17.108 | 16.720 |
| Fonts | 46.854 | 44.448 | 5.14% | 15 | 16.048 | 16.363 |
| Wallpaper pixels A | 22.740 | 20.471 | 9.98% | 16 | 12.366 | 12.330 |
| Wallpaper pixels B | 21.219 | 21.933 | -3.37% | 5 | 13.704 | 13.775 |
| Generated raster | 44.629 | 38.625 | 13.45% | 16 | 17.250 | 17.278 |
| AMD64 component DLLs | 42.405 | 42.010 | 0.93% | 10 | 16.940 | 17.180 |
| x86 component DLLs | 38.457 | 36.800 | 4.31% | 15 | 19.248 | 19.202 |

Arithmetic means at 20 workers. Total pack time on these eight inputs fell 6.12% (106/128 wins). Restore took 0.35% longer. Combined stream size is unchanged at 522,235,734 bytes. At eight workers D574 alone saved 3.62% in pack over 64 pairs, with losses of 0.55% on programs and 1.45% on fonts. D578 checks the unchanged single-worker path on two inputs. The new component samples from WinSxS were first evaluated with the chosen implementation. Those two combined saved 2.54% at 20 workers. Local DLLs can overlap earlier OS samples. The raster is synthetic. Wallpaper B was examined during development and is no longer a blind validation set.

The existing 23-input panel includes the first five rows and 18 unchanged controls from D577. Sum one mean per input. Pack 710.772 to 699.130 ms (1.64% saved). Restore 335.829 to 333.331 ms (0.74% saved). Size exactly 2,333,536,455 bytes for each version. The five active panels account for 10.09 ms of the 11.64 ms pack difference. The inactive controls moved 0.29% in pack and 1.04% in restore on their own. No decoder speedup is inferred. The four standard 610 MB sets and inverted medium do not enter this new branch.

D579 independently times a six-pair job trace. Slack is the mean over workers of time from their final job end to dispatch completion, including barrier and scheduling overhead. Silesia fell from 8.97 to 5.39 ms, programs 3.35 to 2.30, fonts 7.96 to 5.02 and pixels A 4.30 to 2.11. Pixels B stayed at 3.71 ms while dispatch rose from 17.33 to 17.81 ms. The trace supports the queue hypothesis on four inputs. It does not establish why pixels B lost time. Trace instrumentation is excluded from the performance table.

D576 uses fresh processes with a warmup and two measured rounds each for six inputs. Observed working-set peak differences range from -1.80 to +9.57 MiB. Silesia 995,848,192 to 996,954,112 bytes. These samples include the test harness, compressed reference, source and result arrays. They are not isolated codec memory bounds.

## Research record

* D561 and D565 (R461) record dispatch positions, thread cycles, sampled byte statistics and worker completion. timing.py includes a simplified scheduling simulation using median job durations on 20 equal slots. Its simulated slack is not a direct measurement.
* D562 R462-468 tried floors and additive size costs. D563 R469-475 compared order, length, rank and mixtures. Sorting only by size saved 11.99% on Silesia and cost 16.41% on pixels B.
* D564 R476-482 let idle workers publish complete packet prefixes into the private output. Even the best variant lost over 4% on hard. Reject.
* D566 R483-489 tried continuous and stepped collision-based rankings. D567 R490-496 protected apparent low-cost outliers. The latter was sensitive to input order. D568 R497-502 tested the narrower three-group branch. D569 R503-507 mixed in the former weight for high repetition. D571 freezes R514 with a coefficient of eight.
* D570 R508-513 and D572 R515-520 tried opportunistic searches in the next prepared window. Inverted initially saved 2.26% for eight helpers but the follow-up gained only 0.36%. Keep out of the reference. D573 retested the repetition coefficient (R521-524). No stable improvement across both pixel samples and raster justified changing it.

## Verification and replay

2,705 timed-harness restorations across D562-564, D566-574 and D576-578 count warmups. Every one compared the entire restored input and rechecked the source digest. Each process also compared compressed output with its first stream. 688 of these runs used compact.exe. D575 compares both ranking signals and their combined score with independent scalar calculations for 2,264 guard-page cases including short frames, odd lengths and the full 4 MiB. All passed. D571, D574, D577 and D578 cross-check existing R460 fingerprints where available.

Run python -B report.py for paired checks and python -B timing.py for diagnostics. Positive percent means time saved. Each arm line gives job count, byte saving, median ms, paired median percent and wins per phase. The table above uses ratios of sums. Run python -B reference.py with a fresh absolute directory to rebuild the adopted headers. All 12 generated headers matched the measured build byte for byte.

For each executable use the same-named Python generator with its own fresh absolute directory then its PowerShell builder with that directory. The exception is signal.exe, generated by score.py then signal.ps1 to avoid shadowing the Python standard library. Use the same Release dependencies as desktop-r417. Each D-number command file represents its staged run.cmd alongside the listed DLLs in a fresh directory beside AST948Bench1231. inventory.txt records staged SHA-256 hashes before text normalization. No binaries, source datasets or device credentials are included.
