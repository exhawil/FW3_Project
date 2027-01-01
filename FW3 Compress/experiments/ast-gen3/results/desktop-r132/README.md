# Gen3 R132-R134. Short packets and small archives

Base 4862299, Windows x64 Release. NL Desktop via FW3 Transfer, 2027-01-01. The candidate changes only the research build. The shipped 1.1.78 executable and MSI remain R127. The trial executable reuses the release main object, including its version and help banner. Keep its output under the experiment directory. R127 rejects the new packet kind.

## Finding

A normal last packet below 131,072 bytes in R127 is stored verbatim, except for structural fast paths. This affects a small archive as a whole, or a short tail in a larger archive. Many small files together do not imply many short packets. R134 first retains the existing cycle, linear, repair and page plans. For 96 through 131,071 remaining bytes it tries libdeflate level 4 with a strict output limit of n-1, then stores raw if nothing fits. This uses the existing linked library. A sub-128 KiB archive cannot require a Duo job so both directions skip loading FW3Ast.dll and creating a codec context. Unexpected calls into an inactive backend fail. There are no user choices.

Wire tag 9 (Short) carries the existing packet checksum and an eight-byte original checksum, followed by a raw DEFLATE stream. The reader checks the output length, consumes exactly all input, and verifies the original checksum. The scheduler now identifies Linked and Bundle explicitly. Adding a tag above Bundle would otherwise interpret a short frame as a back-reference.

## Measurements

* D264, [independent packet screen](screen.csv). 1,645 local files under PolicyDefinitions and System32. Five rotated passes over each size bucket. Arms 0, 1, 2, 3 and 4 are R127, DEFLATE 1, LZ4, Duo at 4 KiB and up, DEFLATE 4. Candidate encoders here isolate primitive cost on already loaded bytes with reusable contexts. The temporary wire wrapper is specific to this screen. These timings exclude application launch, catalog and file I/O. All decoded bytes were compared. From 4 to 32 KiB DEFLATE 1 cost 37.25 us/file vs 61.20 for Duo. From 32 to 128 KiB Duo cost 135.19 us vs 212.15. LZ4 was faster but larger. CLI measurements below include actual archive overhead.
* D265, [first CLI comparison](cli.csv). 30 files from SysWOW64, three rotations, plus 36 boundary and random inputs. Each file was a separate archive. R132 uses DEFLATE 1 below 128 KiB. R133 moves the Duo threshold to 32 KiB. Files above 32 KiB lost the DLL startup benefit and grew in aggregate compared with R132. Reject R133. R127/R132/R133 totals for the 30 inputs were 1,518,541 / 789,788 / 799,587 bytes.
* D266, [second comparison](hold.csv). 55 different files from Microsoft.NET, PowerShell, Web and Resources, three rotations. R127/R132/R134 totals 1,241,519 / 610,174 / 585,145 bytes. R134 has the best density. Compared with R132 the median extraction wall time increased 0.283 ms. This panel informed the choice of R134, so a third sample was reserved.
* D267, edges.cpp. Each of the levels 1 and 4 passed 6,400 packet round trips, including 4,202 Short packets. All 21,010 malformed cases per arm were rejected. Cases reseal the outer packet after truncating, appending, changing the original digest, or changing the declared size by one. Only aggregate counts were returned.
* D268, [untuned validation](validation.csv). Four rotations on 80 additional files, 20 each from INF, System32/drivers, assembly and Cursors. 320 pairs. One invocation per archive in each direction, including process and storage. Aggregate sizes count one archive per input. Every restored file matched exactly, including its last-write timestamp. Size totals fell 68.68%. R134 won 246 encode and 287 decode pairs. Median paired differences were -0.922 ms and -2.079 ms. Independent medians are below. System directories vary with OS version. These samples are not a representative estimate of all file types.

| Input | R127 bytes | R134 bytes | Pack ms R127 / R134 | Extract ms R127 / R134 |
| --- | ---: | ---: | ---: | ---: |
| Setup information | 267575 | 38496 | 18.032 / 17.123 | 20.422 / 18.041 |
| Drivers | 1446947 | 490231 | 19.040 / 18.338 | 22.638 / 21.639 |
| Managed assemblies | 1074875 | 366652 | 18.929 / 18.009 | 22.804 / 20.708 |
| Cursors | 178571 | 34227 | 18.695 / 17.646 | 22.467 / 18.365 |
| All | 2967968 | 929606 | 18.728 / 17.869 | 22.459 / 20.373 |

The [four fixed 610 MB sets](sets.txt) all kept the exact R127 archive lengths. All 4,000 files and times matched. The 610 MB length leaves a 1,825,920-byte tail at the default frame size. This change cannot recover storage on a normal tail of that size. Single runs were slower than the earlier release runs in both directions. Those runs were separated in time and do not isolate code costs.

D269/D270. [Memory comparison](ram.csv) and [reversed run](reverse.csv). Each process reads all files in path order before timing. Time the complete Gen3 stream including the memory copies to and from contiguous buffers, excluding NTFS, process startup, catalog, pool creation and comparison. Include stream framing. Use one warmup per process and ABBA order. Reverse both input and arm order for the second 20-worker run (reverse.cmd). All 272 iterations round-tripped exactly and every length and encoded hash matched the control for each panel. Median paired time differences in percent follow. Each cell shows encode / decode. Negative is faster.

| Panel | 1 worker, 6 pairs | 20 workers, 6 pairs | 20 workers reversed, 16 pairs |
| --- | ---: | ---: | ---: |
| Easy | +0.03 / -0.48 | -5.17 / -2.92 | +1.74 / +0.64 |
| Medium | -0.59 / -0.23 | -4.58 / +1.05 | -0.45 / +1.74 |
| Hard | +0.53 / +0.14 | +4.91 / +3.74 | +0.19 / +0.44 |
| Random | -0.21 / +0.45 | +2.42 / -0.53 | +0.20 / -0.47 |

**Adopt R134 for separate Gen3 research.** The small archive benefit repeated across all four validation groups. Large-data results are mixed. Medium parallel decode cost was elevated in both orders. Investigate moving short-path decisions out of the main scheduler before production use. Keep release 1.1.78 frozen.

## Reproduction

Use the FW3 Compress 4862299 checkout and Release objects, the same x64 MSVC toolchain, pinned xxHash and libdeflate and the pinned LZ4 source in build/_deps/engine_lz4-src (commit ebb370ca83af193212df4dcbadcc5d87bc0de2f0, screen only). Use a fresh absolute scratch path on each build. Run build.ps1 -Scratch <path> -Mode 134 here. The default generates a separate v134 directory containing the selected C++ code, variant.exe, edges.exe and small.exe. For the other candidates run with mode 132 or 133 under the same scratch parent. The C++ changes are materialized by trial.py and the build reuses application objects. A clean regeneration matched all three measured executable .text hashes. See [binary inventory](inventory.txt).

* Use a new test directory for each panel. Put fw3.exe, FW3Ast.dll and 7z.dll from Release there. Create the named results directory. Use the default Windows PowerShell process and local storage.
* Run small.exe "%SystemRoot%" 0 in cmd for the primitive screen. Run edges.exe for malformed packets. The same edges.cpp can be built with the v132 headers using the compile line in build.ps1.
* For cli.ps1 -Result results, use v132/variant.exe as short.exe and v133/variant.exe as split.exe. With -Hold replace split.exe with v134/variant.exe. For validate.ps1 -Result results use just v134/variant.exe as short.exe alongside the release. For the full release suite run AST/Gen3/release-test.ps1 with short.exe as the executable and -Baseline <path>. Check every process exit code. The raw time columns are milliseconds for CLI, microseconds for small.cpp. Run cli-report.py on each CLI CSV and report.py on screen.csv.
* Run memory.ps1 -Scratch <path> after building R134. Transfer the two mem executables, FW3Ast.dll and run-memory.cmd into a fresh directory beside AST948Bench1231 containing the Baseline directory. Run the command file and ram.py on the resulting ram.csv.

No Silesia measurements or changes to the frozen thresholds. This is a gain in small-archive behavior, not a codec-speed claim on large data.
