# R157-169. Bounded early writes on fresh NTFS extractions

Base 67d67cb, NL Desktop, Windows, Core Ultra 7 265K. The earlier [file-path comparison](../desktop-r155/README.md) found Gen2 ahead of Gen3 on end-to-end restores. Gen2 dispatches independent file runs. Gen3 publishes a sequential stream, which lets the final scatter of small files dominate despite R143. No Silesia or compression changes.

## Screening

D301 on the normal and random panels measured six combinations of launch time and concurrency. R157 instruments the existing approach with four file workers after the first verified scatter. R158/159 raise this to 8/16. R160-162 start before decoding at 4/8/16. All issued all 989 reservations before the last scatter. Additional workers and earlier launches alone did not reliably improve elapsed time.

D302 introduced a speculative read of the last group. R163/164/165 use 4/8/16 workers. D303 repeats in both orders, comparing the instrumented control with R166 (4), R167 (8) and R168 (4 plus a best-effort allocation hint for large temporary files). R166 reduced median end-of-stream work after the reservation join from 67.58 to 32.53 ms across four comparisons. There was no convincing benefit to adding the hint or doubling the workers. Fields first through scatter in these traces are microseconds, measured from immediately before the decode path. issued counts reservation callbacks. ms includes process launch and exit. peak is sampled working set in bytes.

## Candidate R169

The file path retains the full original stream decoder and format. Only consider fresh local NTFS, full extraction, at least eight requested workers, at least 128 eligible small files in the bounded R143 window, and a final group at most 32 MiB after at least two full 80 MiB groups. Only if the first eligible entry starts strictly inside that last group can a preview be used. Strict inequality matters for zero-length files on the preceding boundary. Limit scanning to 32 groups. Other layouts retain R143.

Check the leading header and skip earlier groups by their checked lengths. Decode the final group independently with two lanes using the preceding signature and the original footer. The speculative signature alone cannot establish that the whole archive is valid. Reserve up to 1,024 files with exclusive creation, no sharing and delete-on-close. Four workers can populate those handles and set modification times before the sequential decoder arrives. No early commit. Join before the first relevant scatter and compare the complete preview byte-for-byte with the independently verified final group. A mismatch throws. Only ordinary file publication clears delete-on-close. On unwinding, the future drains before objects it uses are destroyed. Existing files, selections and the ordinary archive format are unchanged. This can cost an extra read, extra codec work, private output, compressed input and scratch buffers. Watch memory and cold-storage costs. No cold-cache claim.

D305 killed only the isolated candidate during reservations. One large temporary was recovered on restart, no partial small file survived, and all 1,000 single-worker outputs matched. Selected extraction, conflict preservation, unchanged source and damage rejection passed. Nine completed large files survived the damaged stream and were verified. The edge test compares 165 files, timestamps and an empty folder at each of four layouts, including an exact group boundary and one byte past it. See safety.txt and edge.txt. These are process-termination checks, not power-loss tests.

## Reproduction

Use the app Release dependencies and an existing absolute scratch directory under the single experiment scratch root. Build D301 with build.ps1, D302 with preview.ps1, D303 with confirm.ps1, D304-306 with candidate.ps1. The scripts generate private source copies in scratch. Do not ship diagnostic builds. D304 and D306 run the actual 1.1.80 Release CLI as control. D305 runs safety and boundary checks. Each D script requires a fresh Gen3D folder in the desktop Transfer receiver beside AST948Bench1231. Stage the files in inventory.txt. Set the corresponding D script as run.cmd. The compare executable comes from the D299 source.

Every timed extraction uses a fresh directory. Archive hashes must remain fixed. Comparison of each byte, path, file count and modification time and disposal happen after timing. Normal OS caches, no explicit flush. D304/D306 each alternate first position within two pairs per set and reverse the order between launches. Save the corresponding trace.csv files as D<number>.csv and run report.py. Negative values on the paired reduction metric mean a slowdown. A second clean build and all three D304-306 executables have identical .text SHA-256 6bfcde131f5fb4e8ef524abf8d9bb6d2861ff7508ef082fd91f04eff28c89f27.

## D304 and D306. Decision

Adopt R169 for Gen3 file restoration research only. The shipping 1.1.80 reader and MSI remain unchanged. The four 610 MB archives match the D299 app3 SHA-256 values. All 32 timed restores verified all 32,000 file contents and modification times. The table shows median milliseconds and the median of the paired reductions, which need not equal the percentage change between medians.

| Panel | 1.1.80 | R169 | Paired reduction | Wins | Paired peak change MiB |
| --- | ---: | ---: | ---: | ---: | ---: |
| Easy | 264.31 | 253.55 | 3.53% | 3/4 | +8.51 |
| Medium | 292.46 | 259.05 | 12.03% | 4/4 | +7.48 |
| Hard | 313.16 | 311.85 | -1.44% | 2/4 | +7.32 |
| Random | 293.26 | 264.05 | 10.31% | 4/4 | +7.20 |

Overall 13/16 wins. The paired median reduction was 8.08% with +7.51 MiB median sampled peak. Sum of elapsed times fell 6.52% from 4660.57 to 4356.78 ms. Hard was inconsistent and the observed peak is not a memory bound. The ordinary validation read is deliberately retained. Next evaluate a wider range of directory layouts, disk cache states and repeated reads before promotion to a shipping version.

The D301 launch script has one trailing space removed for version control. The inventory records the original transfer hashes.
