# AST Gen3 R417-460. Parallel verification of repeat candidates

**R460 adopted for private resident research on R416.** [Patch](R460.patch) and [replay](reference.py). Changes to borrow.hpp, schedule.hpp and window.hpp only. No new packet, app, file I/O path, MSI or installed decoder change. Gen1, Gen2 and the production Gen3 tree are untouched.

## What changed

During the first resident window, idle codec workers now compute the per-frame 509-byte stripe landmarks and the exact key information used by the scout. Each 32-bit entry starts with 17 table bits, 8 tag bits and a 5-bit offset. In each cohort an ordered pass updates the very same hash table and overwrites each entry with the previous record and the new offset, or zero. Each frame can then independently check candidate bytes, extend matches and choose spans. Commit discards speculative late results if the first third failed to qualify. In that case there is no retained cross-group table. Input bytes stay immutable. Subsequent windows keep their asynchronous plan while workers are busy.

The change uses available parallelism before the first dispatch without enlarging the window. At most 4 groups x 48 unique jobs x floor(4 MiB / 509) x 4 bytes of temporary rows, plus up to 12 tables of 512 KiB each. Tables are reused as the R416 index where qualified. The row and table allocation bound excludes small containers, retained prefixes and other backend storage. Widths below 8 and inputs without an eligible window keep their old dispatch path.

## Paired evidence

NL Desktop, Core Ultra 7 265K, Windows x64 AVX2. Same Release FW3Ast.dll and independent reader copy. Inputs are resident. Includes initial plan, encoding, packet framing and publication or full decode. Excludes source assembly, initial allocation of test arrays, pool startup, output prefill, post-run verification and all file I/O. Each test uses one discarded warm round followed by rotation. Times below are arithmetic means per input, milliseconds. All measured rounds count. A smaller time is better.

D552 and D558 use the same selected.exe with opposite initial arms and workload orders, eight measured pairs per workload per run. Arm 0 runs R416 behavior, arm 1 R460. D554 adds 20 other controls with four pairs each. The 23-input aggregate sums per-input means once, excluding rotated, inverted, history and split. The latter four are sensitivities based on existing data. See [input definitions](../desktop-r383/panels.inc). Some Windows samples overlap.

| Input, 20 workers | R416 pack | R460 pack | R416 restore | R460 restore | Bytes in both |
|---|---:|---:|---:|---:|---:|
| Easy | 37.839 | 37.979 | 24.090 | 24.361 | 50,816,646 |
| Medium | 112.593 | 108.372 | 53.311 | 54.611 | 218,288,405 |
| Hard | 56.718 | 56.501 | 27.456 | 27.598 | 591,907,956 |
| Random | 18.066 | 18.098 | 18.251 | 18.202 | 610,003,624 |
| Silesia tar | 43.156 | 41.634 | 14.188 | 14.473 | 67,031,624 |
| System libraries | 53.288 | 50.285 | 26.021 | 26.236 | 90,616,051 |
| Managed binaries | 46.675 | 44.964 | 19.878 | 19.780 | 81,435,350 |
| All 23 | 726.338 | 702.779 | 333.626 | 333.293 | 2,333,536,455 |

Pack time fell 3.24% overall and 3.54% on the 13 windowed inputs. The ten inactive controls still moved 0.92% in aggregate. The four 610 MB panels saved 1.89% in pack and took 1.35% longer to restore. Medium won 15/16 pack pairs and lost 9/16 restore pairs. The separate seven-panel comparison including sensitivities won 103/112 pack pairs, saving 4.09%. Inverted gained only 0.39%. Rotated saved 4.55%, simulated history 5.43%, split 9.74%. The decoder is unchanged and the direction of restore changes varied between runs.

D555 with 8 workers saved 1.50% on seven inputs over 28 pairs. Inverted regressed 2.09% by median paired change. D556 confirms depth zero at width one on two inputs. D557 fresh processes (one warm round plus two measured per arm) include source, stream, output and backend in the peak. Medium rose 0.83 MiB to 2,433,060,864 bytes. Across five inputs the observed peak changes ranged from -10.16 to +0.83 MiB. Do not infer a memory saving from these single process samples.

## Was the R416 slowdown recovered?

D559 and D560 rotate R382, R416 and R460 behavior, with opposite initial orders and six measured rounds each. This independent comparison omits the extra compressed verification buffer. For medium the median pack times were 111.619, 112.987 and 108.209 ms respectively. Restore medians were 57.956, 53.792 and 52.600 ms. Against R382 the sums improved 2.57% on pack (11/12) and 9.40% on restore (12/12), preserving the 2,606,604-byte saving. Against R416 the same run saved 4.02% pack and 1.98% restore. The latter reverses the +2.44% restore time in D552/558, so no decoder improvement is claimed.

On inverted medium, R460 still cost 0.59% in pack versus R382, saved 6.80% in restore and saved 2,160,752 bytes. Investigate first-window coverage and slow final jobs on shifted inputs before expanding the schedule.

## Diagnostics and rejected variants

- D543 R417 times each job. On medium, R416 average end-of-dispatch slack per worker over both windows was 7.57 ms. Prior-group search accounted for 2.79 ms per worker, 0.58 ms in jobs without a past reference. These are elapsed intervals and may include preemption. They do not directly add to wall time. analyze.py prints dispatch, average work, average slack after the last job, search and unused search per worker, publication, duration and search for the last job, then its index and queue ordinal.
- D544 R418-424 changed ordering for jobs with local spans. Inverted improved, medium consistently lost. D545 R425-431 prefetched the previous-group probe stream. Gains depended on layout.
- D546 R432-437 changed scheduling depth. Eight groups helped medium but hurt inverted and hard. D547 R438-441 let idle workers start the next planned window early. This raised temporary capacity and hurt hard. Reject both approaches.
- D548 R442-448 prefetched extra lines in the initial scout. D549 R449-453 parallelized only landmark preparation. This left most of the first plan on the critical path.
- D550 R454-456 also parallelized exact extension. At lookahead 8, mean medium first-plan time fell from 9.17 to 5.68 ms. D551 R457-459 added prior-group prefetch, with inconsistent incremental gains. R460 keeps lookahead 8 and parallel extension alone. First-plan timings are prototype diagnostics only.

## Integrity and replay

All 1,668 timed-harness round trips across D544-560, including warmups, compared full restored bytes and checked source digest. D552/554/555/556/558 alone cover 534 and compare entire compressed streams byte for byte within each process. D557/559/560 use fingerprints for stream identity across variants. D553 tests 54 guard-page layouts, 981 jobs, 1,550 spans and 30 nonempty tables against the original scan, including 72 discarded speculative jobs and 137 unstructured jobs. Three injected exceptions were followed by successful redispatch. These checks cover selected cases, not every possible input.

Run python -B analyze.py and python -B report.py with assertions enabled. In report.py positive percentages mean time saved. Each arm lists jobs, bytes saved and per phase the median milliseconds, median paired percent saved and wins. Sum lines compare total times. D559/560 arm tables use R416 as the base. The three following sums compare 382 to 416, 382 to 460 and 416 to 460.

Run python -B reference.py with a fresh absolute directory to apply R460 on R416. All 12 generated headers matched the measured headers byte for byte. For each executable run the matching Python generator with its own fresh absolute directory then the named PowerShell builder with that directory. Use the same x64 Release dependencies and source setup as desktop-r383. Each D<number>.cmd is the staged run.cmd for a fresh matching Gen3D folder alongside AST948Bench1231. inventory.txt holds hashes before text normalization. No binaries, source datasets or device credentials are included.
