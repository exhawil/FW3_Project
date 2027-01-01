# R182-183. Time from restore to first use

Parent c6ade6f, 2027-01-01, NL Desktop Core Ultra 7 265K, Windows NTFS on the 990 PRO. Same 20 requested workers and normal OS caching. No cache eviction, reboot, installation or format changes. Four 610,000,000-byte panels with 1,000 files apiece. Timings include real process start and exit. Every CLI extraction used an unused destination and the same 1.1.80 archive per panel, matching the D299 SHA-256. compare.exe checked paths, file counts, sizes, byte equality and modification times after the timed reads.

**Decision. Retain R169 as the reference for general use.** Preserve R181 as the direct-write experiment with a faster restore-only median. Its first sequential read penalty rules it out as an unconditional default. R183 retains the cached R169 writer and overlaps reads of disjoint compressed packets. Each request owns its offset and completion event. Bound concurrency by requested workers, packet count, one plus the number of complete 4 MiB in the group, and four lanes. The dispatcher drains all outstanding calls on exceptions before releasing the storage. The preview and sequential verification still read from the same archive. R183 remains experimental. No winner over R169 across all layouts.

## R182 measurements

The C++ driver immediately opens 0000.bin when the child exits. It measures cumulative wall time through 4 KiB, 1 MiB, 16 MiB, 200,000,000 bytes, and all 610,000,000 bytes. The second read of 0000.bin comes after the entire tree. A single consumer uses ordinary synchronous ReadFile with a 1 MiB buffer. No decompression, checksum work or source file reads during these read timers. Launches D316 and D317 use FILE_FLAG_OPEN_REPARSE_POINT. D318 opens normally and additionally times 32 small file reopens. All trees are freshly created regular files.

D316 compared R169 and R181 twice per panel. D317 compared R169 and R183 twice, in reverse panel order. D318 rotated each binary through each of three positions per panel. Medians across 12 runs per arm in D318, ms. Each combined median is computed on whole observations.

| D318 | Extract | First 200 MB read | Extract through 200 MB | Extract through 1,000 files | Other 999 opens | Other 999 reads | 32 reopens |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| R169 | 260.52 | 32.55 | 293.56 | 4072.55 | 3683.44 | 74.15 | 0.479 |
| R181 | 248.85 | 73.45 | 323.01 | 4092.74 | 3665.74 | 73.18 | 0.490 |
| R183 | 258.01 | 32.04 | 290.79 | 4085.14 | 3656.29 | 73.53 | 0.482 |

Across D316 and D318 R181 won 13/20 on extract elapsed, 12/20 through 16 MiB and **0/20 through the full 200 MB**. Across those 20 pairs, 5185.60 vs 5172.38 ms of extraction became 5836.07 vs 6702.66 ms through first file consumption. The full-file penalty disappears on warm reread. First open includes OS and filesystem filter activity. No trace here identifies a specific component. The small-file reopen sample covers 32 entries only.

R183 won 7/8 against R169 on initial extraction in D317, saving 6.05% in sum. In D318 it won 5/12 and took 4.63% more in sum. Keep the desktop stalls, including a 369.99 ms hard restore, in all calculations. Across both, extraction was 0.29% slower in sum, the paired median reduction was 1.71%, and time through the first file was 0.22% slower in sum. D318 R183 won 10/12 through the first 200 MB against R181, with 11.30% less elapsed in sum. All 68,000 files verified in these three launches.

## D319. Integrity and separate layout

R183 recovered from forced process termination, verified 1,000 files with one worker, preserved the conflict marker, honored selection and rejected corrupted input. While testing the same intact archive a read-only parent locked the last byte of the first and then the second group's packet payload. Both trials produced an I/O completion error, left no files and exited with status 1. After unlocking, 1,000 files matched with 20 workers. No simulated API errors. All eight boundary layouts passed (165 files each). No power-loss or disk-full test here.

Seven files with 322,970,121 bytes from 118 Windows libraries matched byte-for-byte with timestamps in all eight restores. R183 won all four pairs (703.72 to 587.19 ms total). The two rounds where R169 ran first contributed most of that 16.56% gain. The other two had a much smaller margin. This is the layout already used in D312/D314.

## D320. Real consumer

Immediately after each extraction, run the installed-version 1.1.80 Release CLI from the staged directory twice to compress the restored folder with 20 workers. Only then compare source and restored files and check both new archives byte-for-byte against the original with fc /b. All 12,000 files and all 24 archives matched. Each row sums four 610 MB panels. One observation per arm per panel, no flush or cache purging.

| Reader used for restore | Restore ms | First pack ms | Repeat pack ms | Restore plus first pack ms |
| --- | ---: | ---: | ---: | ---: |
| R169 | 1056.01 | 2285.43 | 934.34 | 3341.44 |
| R181 | 1084.90 | 2385.34 | 877.10 | 3470.24 |
| R183 | 1079.82 | 2338.44 | 893.14 | 3418.25 |

The first pack took 2.45-2.72 times the repeat. This difference includes any effects of cache residency, per-file first access, system load and background activity. No changes to the packer. Next isolate first open, directory work, reading and codec time in native pack on fresh trees. Test bounded overlap of opening later files with current work. Retain the existing protections on path traversal and replacement and cap handle use.

## Reproduction

Keep all scratch files under AST Bench/Temp/Gen3. Use an absolute empty scratch directory as the only argument to the PowerShell build scripts. Use ../desktop-r157/candidate.ps1 for R169, ../desktop-r170/aligned.ps1 for R181, parallel.ps1 for R183, saving each trial.exe separately. D316 uses probe.ps1, D317 uses detail.ps1 and D318 uses build.ps1 to compile their C++ consumers. Stage the inventory beside AST948Bench1231 on NL Desktop in a fresh Gen3D<number> directory with D<number>.cmd named run.cmd. For D319 only, trial.exe is R183 and edges.ps1 comes from ../desktop-r170. For other launches ref.exe is R169, trial.exe is R181 and r183.exe is R183. Preserve trace.csv and archives.txt as D<number>.csv and D<number>.sha256. D319 logs retain their own names. Run report.py to check the archive hashes against D299, rotation and paired coverage and print medians, paired median reduction, sums, reduction by sum and win counts. Reductions below zero are regressions. Rebuilding in a separate directory confirmed the R183 code digest.

| Binary | Raw PE .text SHA-256 |
| --- | --- |
| R169 | 6bfcde131f5fb4e8ef524abf8d9bb6d2861ff7508ef082fd91f04eff28c89f27 |
| R181 | 531138a99766dc4044cfc43ed78f0908ea68a83fa2c955966dea700001647e3a |
| R183 | 8792c87b83db56fe839440c2fda0e3d3846de1deca438b8e95ab3ed682769c62 |
