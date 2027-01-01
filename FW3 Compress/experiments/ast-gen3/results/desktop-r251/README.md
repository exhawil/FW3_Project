# R251-254. Choose the archive writer from the first group

Adopt **R254 for Gen3 high-output file scheduling research** on the desktop. Keep R219 as the buffered control and comparison point for smaller or mixed files. R243 still handles resident research. The product, MSI, archive format, decoder and compression methods are unchanged. Base 15f21b1.

## Evidence

NL Desktop, Core Ultra 7 265K, Windows NTFS on Samsung 990 PRO. Process launch to exit with 20 requested workers including catalog, publication and close. No forced eviction or durability flush. A first pass reads an independently restored tree just created by Release. A repeat reads that tree again immediately. Neither pass measures cold storage or guaranteed durable writes. Windows cache and scheduling affect results. Both archives must compare byte for byte with the Release reference before saving timings. The restored files are compared with the originals. Each standard panel contains 1,000 files and 610,000,000 bytes. D412 and D413 reverse both panel and initial arm order. Two rounds each alternate the arms.

| Panel | First mean ms R219 / R254 | Time saved | Wins | Repeat mean ms R219 / R254 | Time saved | Wins |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Easy | 530.80 / 531.09 | -0.06% | 1/4 | 138.38 / 133.30 | 3.67% | 3/4 |
| Medium | 459.07 / 449.98 | 1.98% | 2/4 | 241.11 / 226.57 | 6.03% | 3/4 |
| Hard | 362.91 / 351.61 | 3.11% | 2/4 | 264.04 / 198.33 | 24.88% | 4/4 |
| Random | 353.69 / 331.67 | 6.23% | 3/4 | 267.55 / 207.11 | 22.59% | 4/4 |
| Total elapsed ms | 6825.88 / 6657.45 | 2.47% | 8/16 | 3644.30 / 3061.23 | 16.00% | 14/16 |

The paired median time reduction was 0.51% first and 13.54% repeat. Peak working set sampled at 5 ms intervals reached 366.79 / 366.91 MiB first and 348.00 / 347.97 MiB repeat. Peak sampled handles were 221 / 220 and 217 / 200. Summed process CPU time was 20.92 / 19.95 s first and 20.08 / 19.91 s repeat. The initial pass remains uncertain. Only hard and random activated direct output in the separate D415 diagnostic. The other differences cannot be credited to direct writing. All standard SHA-256 records match the R155 Release archive inventory.

## Decision and failed branches

* D409 uses the same metered program on both arms. R251 hands unfinished pre-scans to codec workers if the preceding group finished before planning. Medium R219 exposed less than 1 ms of remaining scan time on each pass. Its repeat did not trigger the policy. Easy had no qualifying scans and spent 312 ms in one gather on the first pass. Revisit the open delay documented in R212 independently. Do not adopt R251.
* D410 tests R252 using an aligned 4 MiB staging buffer and R253 also borrowing packet storage with R56-style alignment. Both use direct output on eligible files. Across one round, R219 / R252 / R253 took 1672.71 / 1747.45 / 1756.58 ms first and 927.39 / 819.37 / 779.08 ms repeat. D411 R253 lost 1.05% on first passes overall and 12.60% first on medium, despite a 14.62% repeat saving. Avoid applying direct output to every large file.
* R254 postpones creating the private output on eligible jobs until the first 80 MiB is encoded. At least 128 MiB input and four requested workers, a fixed NTFS volume and a sector size dividing 4096 are required. Choose direct output when actual unique packet bytes reach 75% of the group, including packet headers. Alias records count once. This uses the existing realignment threshold. The first group is already required, with no additional sample, second pass or manual setting.
* Interruption tracking, rename, error reporting and version checks remain in place. The first page stays private until the entire header is known. Padded packet storage supplies aligned body writes, and fragments use a bounded buffer. A packet can lend its preceding bytes only while exclusively owned by the writer. A final partial page is zero padded and trimmed to the exact archive length before publication. The control still uses ordinary buffered writes. Late file creation can delay reporting an unwritable destination.
* D415 found 4,283,967 / 27,664,274 / 81,071,076 / 83,886,480 packet bytes in the four first groups. Hard wrote 591,900,672 of 591,911,244 bytes through aligned packet spans. Random wrote 609,996,800 of 610,006,766 this way. These counts include small preceding fragments.
* D418 uses the same instrumented binary for both arms with direct selection disabled for the control. In two rounds per panel, mean time waiting for the preceding writer at the group boundary fell from 44.32 to 15.72 ms on hard repeats and 41.72 to 26.38 ms on random repeats. This excludes waits inside worker fences. On the first random pass the mean writer join dropped from 52.52 to 15.96 ms while more input latency became visible. These waits overlap other work and cannot be added to infer codec speed. D409/D418 event columns after panel, round, arm and pass are group index, gather start, read done, plan done, scan done, coordinator start, pool start, pool done, writer join start, join end, send done, jobs, scan cohorts and reader preparation flag. Times are microseconds from pack setup. D418 timestamps do not cover final catalog writes and trim.

## Independent checks and limits

D416/417 use 512 Windows libraries (189,502,248 bytes), small files first and last, reversing panel and arm order. R254 took 0.65% longer first and 4.64% longer on repeats (5/8 and 2/8 wins). Repeat CPU time increased from 4.08 to 5.09 s. D421 confirmed both layouts selected buffered output. A deferred open and the extra work on the first group remain possible costs. No claim of general improvement on this set.

D419 uses 337,004,744 bytes of Windows libraries concatenated in path order, a 142,970,385 byte ZIP and a 118,627,482 byte AST of that input. D420 records the decisions separately. Two pairs per case. Positive percentages indicate less time.

| Input order | First | Repeat | Direct |
| --- | ---: | ---: | --- |
| ZIP, AST | -4.23% | 11.70% | Yes |
| ZIP, AST, original | 5.94% | 3.16% | Yes |
| Original, ZIP, AST | -9.45% | 5.51% | No |
| All | -1.93% | 6.24% | |

Each mixed repeat case split wins 1/2. The measured choice depends on order. The first group does not predict the remainder of heterogeneous input reliably. Do not attribute every timing difference to the selector. Next test how to retain early file creation and avoid alignment work for buffered output without an extra read, and measure changes in the exposed input waits.

## Verification and reproduction

Run python -B report.py with assertions enabled to audit 226 timing rows across all arms and diagnostic runs. D414 blocks four sources, checks interruption and restart, edit, replacement, deletion and resizing, and compares archives at 1, 3, 4, 5, 8, 20 and 32 workers. Release restores 1,240 files byte exactly with timestamps and an empty folder. The separate proof build injects Windows error 112 at packet, header and trim. All three reported insufficient space with no publication or temporary residue. These are fault injections. The source and output checks include 128 and 160 MiB minus one, exact and plus one and archive tails of 4095, 0 and 1 bytes. D422 looked in the wrong restore folder. D423.recheck.txt records the corrected binary comparison. D423 reruns the entire direct-write interruption test. Stopping at 75,497,472 output bytes left one private file, removed at restart. The source, regenerated archive and Release restore passed.

Use a new scratch directory for each PowerShell builder with the existing Release dependencies. Build R219 and the equal and files comparators from desktop-r212. R251 uses meter, R252 buffer, R253 direct and R254 select. The shared code is in build.py and sink.inc. Use gate and proof for fault tests, and timeline for D418. D409 and D418 each stage one executable under both names. D415, D420 and D421 stage proof as trial. See inventory.txt and D<number>.cmd for the exact programs and arguments in each new Gen3D<number> directory next to AST948Bench1231 on the desktop. Copy trace.csv, archives.txt and optional meters.csv and layout.txt as D<number>.csv, .sha256, .events and .layout. D414 and D422/423 have separate safety logs. Exclude generated files, binary payloads and user data from version control.
