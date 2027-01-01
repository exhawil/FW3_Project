# R170-181. How much of a restore is waiting for the writer?

Base 7c5cb54. Research only. NL Desktop, Core Ultra 7 265K, 990 PRO, Windows NTFS. R169 as reference. No changes to pack, compressed bytes, Gen1, Gen2, the shipping reader or MSI. Each comparison uses the entire CLI extracting a fixed 1.1.80 archive to a fresh directory, normal caching, 20 requested workers. No power-loss or cold-cache claims. No Silesia tuning.

## D307-D309. Diagnostics

Each arm ran once per 610,000,000-byte panel. These rows select hypotheses. Process elapsed includes launch and exit. The instrumented stream clock starts before the first group and ends immediately after footer validation. Times below are ms. Measurements include normal scheduler delays.

| D307 R170 | Blocked jobs / jobs | Summed wait | Longest wait | Packet input | Pool incl. waits | Join | Async writer | After writer | Final scatter | Stream |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Easy | 114/152 | 1196.43 | 22.74 | 11.54 | 140.95 | 21.02 | 167.55 | 0.00 | 23.59 | 197.49 |
| Medium | 96/157 | 844.48 | 18.33 | 44.63 | 137.18 | 11.18 | 167.49 | 5.85 | 25.30 | 218.61 |
| Hard | 59/159 | 350.78 | 11.88 | 123.66 | 74.59 | 15.01 | 176.46 | 4.89 | 25.98 | 239.71 |
| Random | 52/146 | 278.01 | 11.17 | 125.47 | 62.92 | 14.73 | 169.41 | 2.69 | 24.90 | 228.39 |

Blocked counts are per job. A single worker can run many jobs. Wait is the sum of time inside the range fence for jobs that encountered an unreleased prefix. Input includes parsing, placement and allocation. Join is time in future.get after the pool returns. After writer is the positive gap between the end of the previous async scatter and the pool returning, summed across groups. The async writer overlaps both input and the pool. The last group includes any residual preview wait and publication. No subtraction of worker sums from wall time. See [D299](../desktop-r155/README.md) for separate engine measurements.

* D307. R170 measures the existing 8 MiB prefix fence. Changing writes to 4 or 16 MiB (R171/172) raised total stream time from 884.20 to 899.44 or 895.40 ms. R173 raised the alternating spare from 8 to 24 MiB on eligible compressible groups. Summed waits fell from 2669.70 to 1957.83 ms. Join rose from 61.94 to 112.40 ms and stream time rose to 933.81 ms.
* D308. R174 handed a whole contiguous region to the file dispatcher. Late prefix publication stalled the next batch. Total stream time rose from 902.36 to 1315.87 ms. R175 and R176 let the first nonempty file release 8 or 4 MiB increments while other files ran concurrently. They took 1002.85 and 930.04 ms.
* D309. R177 sequential caching hint barely changed stream time. R178 used unbuffered writes on eligible files of at least 32 MiB, with a 2 MiB staging buffer for unaligned spans. Aggregate writer duration fell from 686.29 to 602.15 ms but last scatter rose from 106.13 to 153.93 ms. R179 restricted that path to aligned initial pointers and finished the four streams in 912.86 ms against 895.47 ms. The medium writer alone took 227.79 ms. None of the diagnostic builds is a release candidate.

## D310-D312. Staging cost

R180 used up to 4 MiB of staging per active unaligned writer and a single zero-padded page for a short final remainder. The uninstrumented CLI lost 2.97% by sum versus R169 (2194.18 vs 2130.81 ms, 4/8 wins, +7.12 MiB paired median sampled peak). Easy lost 19.30%. Keep the result as a rejection. D311 safety and edge checks passed. The subsequent holdout generator had insufficient DLL bytes. D312 expanded the source pool and used a separate directory. R180 split the four additional pairs 2/4. Data in holdout.csv.

## D313-D315. Aligned writes without staging

R181 changes only temporary outputs to fresh local fixed NTFS folders. Require a sector size dividing 4096, no compression, encryption or reparse flag on the fresh root, no selection or overwrite, at least one 80 MiB group worth of file data and a first full 8 MiB stream write aligned to 4096. Subsequent nonfinal slices of a spanning file continue on the aligned 8 MiB cadence. The last fragment gets one zero-filled page if needed. Truncate to logical EOF and verify the exact length before timestamp restoration and ordinary rename. Unexpected alignment fails closed. The writer retains exclusive ownership until each synchronous write returns. No early release or sharing of the padding page. All other paths retain cached writes.

**Adopt R181 for Gen3 restoration research only.** Each panel ran two pairs per launch. Reverse panel order between launches, alternate the first arm by panel and round. That switches which executable runs first for each panel. The columns show medians over four observations per arm and the median of paired time reductions. The latter differs from comparing the two medians.

| 610 MB panel | R169 ms | R181 ms | Paired reduction | Wins | Paired peak delta MiB |
| --- | ---: | ---: | ---: | ---: | ---: |
| Easy | 267.35 | 253.71 | 1.31% | 3/4 | -0.36 |
| Medium | 281.45 | 258.97 | 0.58% | 2/4 | -0.02 |
| Hard | 275.67 | 263.75 | 4.01% | 4/4 | +0.12 |
| Random | 271.42 | 254.16 | 6.22% | 3/4 | +0.39 |

Total wall time fell 4.44% from 4388.167 to 4193.532 ms. The median paired reduction was 3.26%, with 12/16 wins and +0.027 MiB median sampled peak working set. D313 saved 8.08%, D315 only 0.64%. Both medium pairs in D315 regressed. No claim of a universal speedup. All 32,000 files in this final comparison matched. The next useful comparison is time to first use of the restored data, since bypassing the cache can move work to the first reader.

### Independent layout and safety

The separate layout used 322,970,121 bytes from 118 Windows DLLs streamed locally into seven files. D312 and D314 have identical source content SHA-256 values. Their archives differed by seven bytes across launches, with fresh timestamps. Within each launch all restores use the same archive, checked before and after. D314 elapsed sums fell from 737.76 to 584.87 ms (4/4 wins). Two pairs contributed most of this gain. This layout was separate from the four panels and already used at D312. It is not a blind new corpus or a prediction for every folder.

D307-310 and D313/315 verified 96,000 exact files across 96 standard runs. Each run checked bytes, paths, count, lengths and modification times after timing. The archive SHA-256 values match D299 app3. In addition each DLL pair was checked with fc /b and metadata comparison. D314 forced termination with an open temporary, restarted successfully, checked complete files left behind, compared a single-worker extraction of all 1,000, exercised selection and conflict handling, rejected a flipped payload byte, and matched all 165 entries at eight layouts including +/-1 around 80 MiB and a 4095-byte remainder. See safety181.txt and edge181.txt. No new disk-full or physical power interruption test. This desktop covered one drive. Removable devices, more file systems, volume filter drivers, post-extraction cache effects and sustained SSD pressure need separate qualification.

### Reproduction

Use existing Release dependencies and an empty absolute scratch directory. Run ../desktop-r157/candidate.ps1 with that path to build the reference and save trial.exe as ref.exe. Build each new trial.exe by passing a scratch path to build.ps1 (D307), large.ps1 (D308), direct.ps1 (D309), candidate.ps1 (D310-312), or aligned.ps1 (D313-315). The scripts generate private C++ copies only. Diagnostic executables require AST_TRIAL set by test.ps1. The official 1.1.80 CLI and DLLs generate the input archives. Copy each listed inventory to a new Transfer receiver Gen3D<number> directory beside AST948Bench1231, using the corresponding D<number>.cmd as run.cmd. safety.ps1 and edge.ps1 come from ../desktop-r157. D311's incomplete holdout phase is superseded by D312. Run report.py after copying each successful timed trace.csv and archives.txt to D<number>.csv and D<number>.sha256. Report optional exe arguments print raw PE .text section digests. Rebuilding R181 in a clean scratch directory returned the same .text digest as both timed builds.

| Binary | SHA-256 of .text |
| --- | --- |
| R169 | 6bfcde131f5fb4e8ef524abf8d9bb6d2861ff7508ef082fd91f04eff28c89f27 |
| R180 | 30e9a168a4d95b164e3930e46d48dba8006ff7cbda8001fe741d1c1d72d6f63e |
| R181 | 531138a99766dc4044cfc43ed78f0908ea68a83fa2c955966dea700001647e3a |
