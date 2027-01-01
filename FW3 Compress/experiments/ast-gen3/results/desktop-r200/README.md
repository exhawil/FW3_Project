# Gen3 R200-211. Parallel reads within a file

Research base a8e4369. NL Desktop, Windows NTFS, Samsung 990 PRO, Core Ultra 7 265K. Release 1.1.80 supplied fw3.exe, FW3Ast.dll, 7z.dll and the control archives. The local build host compiled the trials. All timed tests and archive comparisons ran on the desktop. Gen1/2, Gen3 product files, container, codec, restore path and MSI remain untouched.

## Why look beyond small files?

D339 (R200) recorded microseconds from pack setup for each file in a shared diagnostic binary. Record creation and CSV writing add overhead. Use [the event summary](times.txt) for attribution, separate from the clean timing comparisons. The big_open_last column is the latest time a big file was both requested and available, so it includes delays before demand. Columns prefixed sum are worker-ms that can overlap.

On easy, R199 reopened all 989 small files in both fresh trials. This cost 178.14 and 216.44 worker-ms. Second version checks added 6.86 and 8.61 worker-ms. First version queries plus close used 54.00 and 33.21 worker-ms. The final small-file interval from first request to last completion lasted 11.19 and 13.78 ms, vs 2.76 and 2.60 ms under R192. R199 repeats issued only 9 and 7 reopens. The remaining demand opens kept that interval near 14 ms.

Two 50 MB files had much larger waits before the first read. In the first easy R199 measurement they started opening near 3 ms, were requested near 170 ms and became available near 430 ms. They delayed the same group, so the two waits must not be added. R192 also encountered this behavior. The earlier 8.49% easy slowdown is not a stable estimate of the reopen penalty. Neither the trace nor the corpus identifies which OS component caused the wait. The first 200 MB file spent 87.44 ms inside size check, read and completion across its slices. That work also happens on reuse.

## R201-209 screening

D340 tried opening larger files in reverse order or delaying the start of small-file opens while big requests remained in flight. Every configuration retained the R199 metadata comparisons. Two rounds on easy and medium. Aggregate CLI milliseconds including trace production follow. Deferring smaller requests did not clear the large first-open stall. See [D340 event summary](pace.txt).

| D340 | Fresh | Repeat |
| --- | ---: | ---: |
| R199 | 1861.74 | 853.58 |
| R201 reverse | 1941.68 | 893.97 |
| R202 up to 28 ms | 1965.20 | 849.32 |
| R203 up to 90 ms | 1999.69 | 882.48 |

D341 and D342 switched principles. Supply multiple disjoint ranges to overlapped ReadFile using the same handle. D341 dispatches a second set of workers inside each long slice. D342 uses a single work list for whole files and stripes, with a fixed concurrency limit in the gather stage. One round on all four panels per screen. R199 labels here are control branches in each screening binary. Compare within each run.

| Screen | Width | Fresh ms | Repeat ms |
| --- | --- | ---: | ---: |
| D341 R199 | 1 | 1746.35 | 969.35 |
| R204 | 2 | 1681.42 | 932.57 |
| R205 | 4 | 1754.74 | 947.68 |
| R206 | 8 | 1644.20 | 906.08 |
| D342 R199 | 1 | 1814.89 | 991.41 |
| R207 | 2 | 1726.08 | 951.54 |
| R208 | 4 | 1668.33 | 896.30 |
| R209 | 8 | 1670.14 | 919.37 |

## Clean builds

R210 [candidate.py](candidate.py) limits a slice to eight reads, R211 [four.py](four.py) to four. Both use the R199 input window and change checks. Enable overlapped input for files of at least 16 MiB with four or more workers. Each group of up to 80 MiB splits its individual file slices at a target of at least 8 MiB per range before rounding the stride up to 64 KiB. Stripes are capped by worker count. The final range consumes the exact remainder. The same dispatch owns whole files and ranges. The lookahead, codec and output workers still run separately.

One call_once per split slice claims or continues one handle and checks length. An exception is shared across stripes so no worker retries a consumed claim. Every read owns its completion event. Ranges write directly to disjoint spans of the normal input buffer. Dispatch joins all workers before closing or moving a shared handle, including on failure. The work list is reused across groups. Extra per-entry pointers cost memory on exceptionally dense groups. No second payload buffer or new byte ordering is needed.

## Decision and clean tests

**Adopt Gen3 R210 for parallel input research.** Keep R192 as the speed control, R199 for lower handle and CPU use, R169 for restore. R211 is a four-way experiment. No change to user choices or the shipping build.

Twenty requested workers. Each arm receives its own freshly extracted 1,000-file, 610,000,000-byte tree per panel and round. Measure process launch to exit, then immediately repeat on the same tree. No cache clear. Verify source trees against the original files and timestamps after timing. Compare SHA-256 and fc /b against the corresponding 1.1.80 archive. The four panel hashes were checked against D299. D343 used a rotating order, D345 traversed panels in reverse and reversed all four arms within each panel between rounds. D343 and D345 together verified 112 timed archives and 56,000 restored files. The common R192/199/210 arms had 16 paired rounds each. Metrics below are sums of elapsed milliseconds with peaks across those 16 observations, sampled every 5 ms. Very brief peaks and final CPU increments can be missed.

| Arm | First ms | Repeat ms | Max handles first / repeat | Peak MiB first / repeat | CPU seconds first / repeat |
| --- | ---: | ---: | ---: | ---: | ---: |
| R192 | 6839.13 | 3880.94 | 1192 / 1188 | 368.51 / 347.33 | 18.36 / 16.06 |
| R199 | 6849.55 | 3975.45 | 211 / 194 | 365.21 / 346.85 | 18.75 / 16.52 |
| R210 | 6785.16 | 3665.33 | 220 / 215 | 367.24 / 347.63 | 19.73 / 19.19 |

Time saved by R210 relative to each control. Each cell compares sums across four pairs per panel. Positive favors R210.

| Panel | First vs R192 | First vs R199 | Repeat vs R192 | Repeat vs R199 |
| --- | ---: | ---: | ---: | ---: |
| Easy | 3.06% | 2.88% | 11.85% | 22.46% |
| Medium | -0.99% | 4.31% | 3.17% | 1.05% |
| Hard | -0.74% | -5.78% | 9.81% | 8.81% |
| Random | 1.02% | 0.22% | -1.26% | 1.47% |
| All | 0.79% | 0.94% | 5.56% | 7.80% |

First pack won 8/16 against each control. Median paired savings were -0.30% vs R192 and 0.11% vs R199, which does not establish faster first packs. R210 lost every hard first pack to R199. Repeats won 12/16 against each control, with paired medians 7.36% vs R192 and 7.83% vs R199. The lower elapsed time trades off CPU, about 19.46% more sampled repeat CPU vs R192. D345 alone showed R211 saved a further 4.61% on repeat vs R210 (6/8) while first pack took 1.76% longer in sum despite 5/8 wins. Keep R210 as the better-tested compromise. Next study throttling of overlapping reads when background opens are slow, without testing for any particular corpus identity.

D346 used a separate Windows layout selected after freezing the variants. 118 libraries, 293,506,616 bytes, including ten at least 16 MiB. Directory order and sizes differ from the earlier 118-library checks. Some files may overlap with those tests. Each comparison used two opposite orders. All 16 archives matched. Against R192, R210 cut total first time from 468.04 to 448.38 ms and repeat from 328.17 to 302.30 ms. Against R199 (452.28 / 296.80 ms), R210 saved 0.86% first and lost 1.86% repeat. Each comparison split 1/2. R211 used 486.82 / 294.32 ms. This test is a correctness and generalization check with insufficient trials to claim a ranking.

## Where the time went

D348 used [ranges.py](ranges.py) in a separate diagnostic build. Both arms take the clean R210 work-list path, with width forced to one and synchronous reads for the control. It is an isolation experiment, separate from the end-to-end comparisons above. Two rounds on each of easy and hard. [Range verification](range-report.py) checks every file offset and length for gaps and overlaps across 16 packs. All archives matched. For each 200 MB first file, sum the interval from the earliest start of a read after handle acquisition to the last completed read within each of three 80 MiB groups (a partial final group). Exclude time between groups. This measures read time with the OS cache active, not raw SSD bandwidth.

| Mean over four pairs | Serial, 3 ranges | R210, 19 ranges | Saved |
| --- | ---: | ---: | ---: |
| Fresh | 88.05 ms | 48.90 ms | 44.47% |
| Repeat | 55.33 ms | 25.38 ms | 54.14% |

[Per-file summary](ranges.txt) also includes summed worker time and elapsed time across all groups of the first file. Most of the isolated win disappears from first-pack elapsed times when the pipeline reaches other outstanding files. R210 does not solve the open delays seen in [D339](waits.txt).

## Integrity and limits

D344 used [check.ps1](check.ps1) and [boundary.ps1](boundary.ps1) on the R210 build. D347 repeated them with R211. Each used a fresh 1,240-file, 505,346,424-byte tree with empty files, empty directory, 16 MiB minus one / exact / plus one, 80 MiB minus and plus one, and two longer files with unaligned endings. Worker requests 1, 3, 4, 5, 8, 20, 32 all reproduced the Release archive byte for byte. The shipping reader recovered all file contents, sizes and modification times, plus the empty folder.

Blocking either of two large files and two small ones caused clean failure, including a shared handle open. Killing each trial while its temporary was visible left one temporary that was removed on restart. A separate gated build paused after one speculative close. In-place edit preserving mtime, replacement preserving length and mtime, deletion and resize were all rejected without an archive or temporary. The test restored the parent time and the clean trial reproduced the control archive. The early-close policy also switched at 161 files, excluding six directories. See [R210](safety344.txt), [R210 threshold](boundary344.txt), [R211](safety347.txt), [R211 threshold](boundary347.txt).

The guarded interval starts at the speculative open and ends at the consuming read. Neither a source-tree snapshot nor post-read change detection is provided. No disk failure injection, POSIX timing, remote-storage or uncached-device testing in this series. The Windows reader uses an event per outstanding range and waits for the result before any event or buffer is released. The CPU and handle tradeoffs may differ on a different filesystem or with a different filter stack.

## Reproduction

Use clean Release dependencies at the parent revision. Each PowerShell builder takes a separate empty absolute scratch directory under AST Bench Temp. Name outputs as listed below. The scripts generate and compile C++ sources in the scratch directory. To build a diagnostic directly use a copy of meter.ps1 replacing its generator name with the corresponding .py filename. The measured quick builds reused unchanged file.obj, tree.obj, stream.obj, main.obj and compare.exe from the meter build and recompiled archive.cpp. Never set a trial arm on the production executable expecting research behavior.

| Runs | Executables |
| --- | --- |
| D339, D340, D341, D342, D348 | trial.exe generated by meter.py, pace.py, stripe.py, flat.py, ranges.py respectively |
| D343, D345, D346 | ref.exe from ../desktop-r184/candidate.ps1, low.exe from ../desktop-r193/budget.ps1, trial.exe from candidate.ps1 |
| D345, D346 | also four.exe from four.ps1 |
| D346 | also windows.exe from ../desktop-r184/windows-build.ps1 |
| D344, D347 | trial.exe from candidate.ps1 or four.ps1 respectively, gate.exe from gate.py or gatefour.py |

Use [inventory](inventory.txt) and each D<number>.cmd as run.cmd inside a new Gen3D<number> folder in Transfer Received, next to AST948Bench1231. Use fresh IDs if existing folders would collide. Preserve the results directory trace.csv as D<number>.csv and archives.txt as D<number>.sha256. For D339/340 pass meter.csv to times.py to regenerate times.txt / pace.txt. Pass the extra argument details to times.py for D339 waits.txt. Use range-report.py with D348 meter.csv for ranges.txt. Only summaries of the per-file timelines are tracked. Run report.py here with Python assertions enabled. Windows archive hashes depend on the local DLLs and folder times.

PE raw .text SHA-256 digests matched across independent rebuilds of each final variant.

| Arm | SHA-256 |
| --- | --- |
| R192 | 22a7da17ec95c1f939c96da23d3747ae4cea38c4b7431cf498e8beea1e560a25 |
| R199 | 37f35e8b9446ffc37459b52ee73e4711eb82c81e7799df90978516ebd2f06275 |
| R210 | 80046792b7567fe195fcb670f51dfdbc320d32fedda840a2db0db9871cc80f19 |
| R211 | 09128ad32d462d41e2108b464279de7a652fd5453a70396e2945912f1c822732 |
