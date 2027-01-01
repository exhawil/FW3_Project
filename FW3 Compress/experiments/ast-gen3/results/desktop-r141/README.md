# Gen3 R141-143. Overlap output creation with verified streaming

Based on a4fde83 and the [R134 CLI](../desktop-r132/README.md). NL Desktop, local NTFS. The archive format, compressor and R137/R140 resident-memory experiments are unchanged. No tuning or measurements on Silesia. This is a research build only.

## D277. Where the time went

R141 instruments the R134 extraction path. The [profile](profile) includes CLI time and per-set diagnostic traces. B records contain the first and next catalog indices, raw length, start and wall duration in milliseconds. T records are index, calls and accumulated milliseconds. Indices 0-4 measure exclusive creation, write, timestamp, finalization and close for direct files. Indices 5-7 cover pending-file initialization, writing and finalization. Index 8 is elapsed extraction time inside the CLI. Index 9 is unused. The sums include overhead and simultaneous work across threads. Do not add them to wall time.

Each 610,000,000-byte set starts with large files. The last 22,797,440-byte scatter alone took 191.85-197.55 ms. The 990 direct files (including one 10 MB file) spent about 95% of their aggregate measured time in CreateFileW. This identifies an opportunity to overlap operations even when reading the compressed archive faster makes little difference.

## D278. Can creation run ahead?

R142 launches up to four extra workers after catalog validation, before decoding. They use CREATE_NEW with no sharing, open-reparse-point and delete-on-close. No reservation ever replaces an existing file. The first scatter touching the reserved range joins the entire job. The [two-pair screen](screen.csv) cut paired times 23.94-29.56% across all four sets. This prototype can get too far ahead of verified data or make a scatter wait for unnecessary opens.

## D279-280. Bounded reservation

[R143](lookahead.inc) waits for the first verified scatter to finish before launching. Only full extraction to a freshly created local NTFS destination with at least four requested workers qualifies. A single window considers at most 1,024 files up to 128 KiB each starting at least 64 MiB into the decoded stream. It takes at least 64 eligible files to start. These are scheduling limits, not format constraints. A single-scatter archive never launches. The workers are additional to the codec pool and do not change its requested size.

* The first output range ending at or after the earliest candidate signals stop, then joins before it touches any of those targets. Equality handles zero-length files. The future is destroyed before the plan or index vector, including on decoder exceptions.
* Each reserved handle has one owner, moved into the existing verified publication path. Only a complete file can clear delete-on-close after writing and setting the timestamp. A split file drops its reservation and uses the normal temporary-file transaction. Creation failures fall back to the regular collision-safe path. Existing folders and filtered extraction skip the optimization.
* A reserved name can appear temporarily in a directory listing. Directories can remain after an error. This has per-file publication semantics. Already verified, completed files may survive a failed archive. Handle and filesystem metadata costs extend beyond the process working set.

[Safety checks](safety.txt) killed only our own R143 process as soon as a small reserved file appeared. No empty reservations survived exit. One large temporary remained until the next CLI extraction, which recovered it. Single-worker restore matched all 1,000 files and timestamps. Selection extracted one requested file. A conflicting marker and input archive were unchanged. Flipping a byte before the end tag in a scratch archive failed extraction. Nine already complete large files were retained and verified with SHA-256. No temporary or reserved file remained there. This tests process death, not power failure.

## D280. Paired results

[Four pairs per set](validation.csv), alternating which executable goes first. Same R134 archive in each pair. The stopwatch covers process launch to exit with 20 requested threads and new destination folders. It excludes compression, comparison and cleanup. No forced disk flush or cache reset. The peak column is sampled process peak working set at 5 ms intervals. All 32,000 restored files matched byte for byte, including their modification times. R143 won all 16 pairs.

| Panel | R134 median ms | R143 median ms | Median reduction within pairs | Peak MiB R134 / R143 |
| --- | ---: | ---: | ---: | ---: |
| Easy | 421.52 | 285.16 | 32.23% | 152.4 / 153.0 |
| Medium | 438.70 | 343.66 | 21.88% | 179.8 / 180.3 |
| Hard | 491.94 | 319.31 | 34.58% | 228.9 / 229.8 |
| Random | 436.88 | 311.75 | 29.75% | 213.0 / 213.6 |

The paired percentages are medians of 1 - candidate/control. The absolute control timings differ between D278 and D280. Do not rank R142 against R143 from different runs.

## D281. Separate boundary check

[Generated inputs](boundary.ps1) include an entry spanning an 8 MiB boundary, an empty file at 80 MiB, a second large region, four subdirectories and more small files than the reservation cap. [All three runs](boundary.csv) restored all 1,125 files with exact contents and timestamps. R143 took 361.56 ms with four requested threads. The single 20-thread comparison was 334.30 to 314.54 ms (-5.91%). This is a correctness check with a different layout. The four fixed panels present an especially favorable case for overlapping work.

**Decision.** Adopt R143 in the Gen3 research file reader. Do not change the installed app, Gen1, Gen2 or the frozen competitors. This does not measure standalone decompression or improve compression ratio. Next investigate how much overlap is available without a long prefix of large files, keeping the directory and handle limits explicit.

## Reproduction

Use the existing 1.1.78 x64 Release dependencies and build-all.ps1 -Scratch <fresh absolute path> with VS 2022 and Python. The builder copies the R134 sources to scratch and applies [the candidate changes](prepare.py). Run each experiment in a separate fresh directory beside AST948Bench1231 on NL Desktop. Make a result directory inside each. Copy Release/FW3Ast.dll, v134/variant.exe as test134.exe, and the candidate's variant.exe as testN.exe. Include match.exe or match1125.exe for D281.

* D277 uses extract.ps1 results 1 141. D278 uses extract.ps1 results 2 142. For D280 use extract.ps1 results 4 143. Summarize disk.csv with [disk-report.py](../desktop-r135/disk-report.py). The final script accelerates deletion outside the stopwatch compared to D277/D278.
* D279 uses safety.ps1 results 143. This script kills its own newly launched extraction and damages only its disposable archive. D281 uses boundary.ps1 results.
* The [inventory](inventory.txt) lists run, file, SHA-256 and code-section SHA-256. Before cleanup, verify.py checked transferred file hashes and reproduced the executable code sections using a second clean build. It expects an AST scratch root with r141/repro and Gen3D277 through Gen3D281, plus the last run number.
