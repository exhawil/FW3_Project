# R184-192. Overlap first file opens with Gen3 compression

**Adopt R192 for Gen3 packing research only.** Base b6c071f, 2027-01-01. NL Desktop, Windows NTFS, Samsung 990 PRO, Core Ultra 7 265K, 20 requested workers. The earlier [D320 experiment](../desktop-r182/README.md) found much higher costs on a freshly extracted tree than on immediate reuse. This series changes scheduling only. No new codec, container, generation link, installed app or MSI. R169 remains the reader reference.

## Where the extra time went

D321 R184 adds timers to the current gather path. Each row is the sum of four 610 MB panels. The stream loads the next group while processing the current group. CPU pool wall includes any waits on the previous writer and scheduling, and input wait includes planning and scouting after reading. It excludes the initial synchronous load. The two timers do not partition the entire CLI.

| R184, ms | CLI elapsed | Wait for next input | Pool wall |
| --- | ---: | ---: | ---: |
| First pack after extraction | 2385.86 | 1614.35 | 393.83 |
| Same folder, repeat | 896.70 | 153.86 | 393.93 |

The increase in input wait accounts numerically for about 98% of the difference in elapsed time. This does not attribute the delay to a specific driver. The sum of per-job open times overlaps across threads. On easy, 989 small file opens summed to 5369.08 worker-ms and 11 large opens to 916.76 worker-ms. On repeat these fell to 147.98 and 1.30 worker-ms. The pool barely changed between passes.

## Screening

One fresh and one immediate repeat per panel per arm. Sums in ms. All 64 packs matched their reference archives byte for byte. R184-187 instrument the same stream. R188-191 let the foreground claim a slot instead of waiting on the entire queue.

| Trial | Input scheduling | First | Repeat |
| --- | --- | ---: | ---: |
| R184 | Existing 20-lane gather | 2385.86 | 896.70 |
| R185 | Raise gather ceiling to 48 | 2367.62 | 914.43 |
| R186 | Open up to 1024 late small files, 20 lanes | 1944.28 | 985.65 |
| R187 | Same, 48 lanes | 2159.16 | 890.65 |
| R188 | Open in catalog order, 8 lanes | 1875.00 | 889.21 |
| R189 | 16 lanes | 1598.33 | 895.75 |
| R190 | 24 lanes | 1668.23 | 998.50 |
| R191 | 32 lanes | 1801.35 | 959.81 |

Extra lanes alone provided little benefit. The 48-lane small-file variant spent less time waiting on the next input than the 20-lane variant, while the pool cost rose from 470.90 to 645.86 ms. R189 led on hard and random, R190 on easy and medium. R192 uses the requested count capped at 24 in the open dispatcher. This test used 20. The input gather and codec pool are distinct, so this is not a process-wide thread limit.

In D321/D322 prepare is pack entry to prepared cursor and queue launch, open_small and open_large are summed worker-ms, read includes size checks, gather includes the last gather, and ahead overlaps the foreground. In D321 join measures the wait for the entire queue. In D322 it sums the waits inside take. wait_write measures only the remaining time in the previous writer future. All times are in ms. Peak parallel opens can include foreground requests.

## Candidate

[candidate.py](candidate.py) generates a private C++ variant of R169. It starts lookahead only with at least four requested workers, at least 128 MiB total and eight remaining catalog rows. Each window is bounded to 1024 catalog positions. A continuation keeps its original file handle. When the gather cursor has consumed the previous window, join the previous producer and start the next window at a group boundary. Directories consume positions but never receive a file handle. A large gather may pass the window, using ordinary opens for the remaining files.

One atomic claim decides between foreground and background. A consumer waits only for an open already in progress. Both errors and successful handles use the same release/acquire handoff. The selected handle is size-checked on consumption, used for reading, and closed after its last slice. Existing path handling and sharing modes are unchanged. During unwinding the stop flag prevents further claims and the future drains before storage destruction. Archive publication follows normal validation. An open file can remain locked against changes for longer than before. Test handle limits, live edits, long paths, slower storage and nonlocal inputs before any product rollout.

## D323 and D326. Uninstrumented pairs

Control is the 1.1.80 Release CLI (R148). Every arm receives its own new tree restored by the same control binary. Immediately pack the new folder and pack it again before comparison. Within a panel swap first position between rounds. Reverse panel order and swap the first arm for the second launch. All archives retain the D299 SHA-256 values. All 64 timed outputs matched the source archives via fc /b. The comparison executable also verified all 32,000 input files against the original sources including lengths and modification times.

| Panel | First Release median ms | First R192 median ms | First reduction by sum | Wins | Repeat reduction by sum |
| --- | ---: | ---: | ---: | ---: | ---: |
| Easy | 959.51 | 547.56 | 43.06% | 4/4 | 3.17% |
| Medium | 558.45 | 433.76 | 21.79% | 4/4 | 5.05% |
| Hard | 445.85 | 374.13 | 17.15% | 4/4 | -2.69% |
| Random | 451.11 | 378.45 | 16.38% | 4/4 | 8.64% |

Across 16 fresh pairs R192 won 16, reduced total elapsed time from 9653.09 to 6918.32 ms (28.33%), and gave a median paired reduction of 19.76%. Per pass over all four panels this averages 2413.27 vs 1729.58 ms. Repeats won 9/16, 4041.46 vs 3895.75 ms total (3.61%), with median paired reduction just 0.81%. Repeat gains are inconclusive. The median fresh paired change in sampled peak working set was +15.89 MiB. Maximum observed process handles increased from 193 to 1186 on fresh runs and up to 1191 on repeats. Process metrics sampled while waiting at 5 ms intervals can miss the final peak. CPU is the last observed cumulative process time, not an exact instruction cost.

## Recovery and separate layout

D324 passed two exclusive-source lock cases but its termination trigger missed the process. The pack completed normally. D325 polled the exact scratch directory directly and allowed an earlier trigger. It forced termination with 1195 handles observed. One temporary file was left, no final output was published, and a subsequent run removed the temporary and reproduced the same archive. Both locked input failures left no archive or temporary. At 1, 4, 8, 20 and 32 workers the 287,531,329-byte generated layout yielded the same archive as Release at 20. Release restored the candidate archive and all 1,240 files matched, including timestamps, plus an empty directory. See [D325](D325.txt). No power interruption or disk-full trial here.

D327 used 118 separate Windows libraries, 327,253,520 bytes, each retained as its own file. These are from the same local library pool used in earlier reader experiments, with a different layout from the four development panels. First packs won 3/4 and saved 3.30% by sum (948.88 to 917.60 ms). Repeat packs won 3/4 and saved 13.58% by sum (640.52 to 553.56 ms). All 16 output archives matched byte for byte. This is evidence of layout dependence. Freshly extracted data does not represent a cold boot or all real-world inputs.

## Reproduction

Use Release dependencies and an empty absolute scratch directory under the AST Bench temp root. Pass the scratch directory to measure.ps1 (D321), overlap.ps1 (D322), or candidate.ps1 (D323-327). windows-build.ps1 builds the D327 verifier. The SHA-256 digest of the raw R192 PE .text section was 22a7da17ec95c1f939c96da23d3747ae4cea38c4b7431cf498e8beea1e560a25 in a clean rebuild and all final timed and recovery checks. Stage the inventory with each corresponding D<number>.cmd as run.cmd in a new Gen3D<number> directory beside AST948Bench1231 on NL Desktop. Keep the original 1.1.80 files. Store trace.csv and archives.txt as D<number>.csv and D<number>.sha256. D324 and D325 use safety.txt. Run report.py to validate the row counts, pair coverage, order, archive identities and compute the tables. Next investigate reducing the number of retained handles and tracking the oldest outstanding file without changing a single archive byte.
