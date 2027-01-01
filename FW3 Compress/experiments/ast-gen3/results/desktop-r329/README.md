# AST Gen3 R329-382. Sparse exceptions in parallel word streams

**R382 adopted for private research** on R328. The independent [R382 patch](R382.patch) changes five stream headers. There is no change to Gen1, Gen2, the installed Gen3 reader, the app or the MSI. Shrink modes 6 and 7 require this private reader. No claim of archive compatibility or disk throughput is made.

## Final paired results

NL Desktop, Core Ultra 7 265K. D519 and D525 use the same selected.exe with the same Release FW3Ast.dll backend and a second copy for the independent decoder. Arm 0 is R328, arm 1 R382. Per width and input each run discards one warm pair and alternates 12 pairs. D525 reverses both the initial order and the order of the four groups. Source and stream fingerprints agree between runs. Times below are sums of all 96 pairs per width, with no excluded outliers. Size counts one complete stream for each of the four sorted input groups from desktop-r298 (81,160,042 bytes total). These are development panels from one Windows installation.

| Workers | R328 bytes | R382 bytes | Saved | Pack ms | Restore ms | Faster pairs pack / restore |
|---|---:|---:|---:|---:|---:|---:|
|20|4,332,146|4,231,027|2.33%|365.9888 to 358.6744 (-2.00%)|139.8196 to 139.6391 (-0.13%)|58 / 56|
|8|4,150,777|4,089,530|1.48%|384.2576 to 382.2264 (-0.53%)|153.8342 to 153.4960 (-0.22%)|49 / 48|
|1|4,123,068|4,057,237|1.60%|906.6690 to 894.9947 (-1.29%)|400.3348 to 396.0009 (-1.08%)|56 / 47|

At 20 workers the pack advantage was 2.08% and 1.91% in the two runs. Restore changed from 0.23% slower to 0.52% faster. The small differences in timing, especially restore and 8-worker results, are consistent with run variation. Count the repeatable byte saving as the primary gain. The timer includes preprocessing, queueing, codec, metadata and in-memory framing. It excludes process startup, file loading, output initialization, file catalog, filesystem operations and final byte comparison.

| Group at 20 | R328 bytes | R382 bytes | Pack time saved | Restore time saved |
|---|---:|---:|---:|---:|
| Mixed INF |2,631,157|2,535,402|3.75%|3.37%|
| MOF |831,622|827,905|3.87%|-1.62%|
| English MFL |194,202|192,555|-0.75%|-4.01%|
| Korean MFL |675,165|675,165|-0.02%|-0.26%|

The original 209,078 byte gap between 20 workers and one came entirely from INF. D497 kept 39 jobs and shifted the first boundary by thirds of the remaining slack, in multiples of 512 bytes. This added 4,527 to 11,088 bytes. Restoring 4 MiB jobs at 20 workers reproduced the serial size but lost 10.46% in pack and 30.32% in restore (paired medians). This implicates fragmentation and the placement of resets together. It does not isolate a universal cost per reset. R382 saves 95,755 bytes on INF at 20 but also 60,467 at one. Across the four groups the gap falls to 173,790 bytes, a net reduction of 35,288 or 16.88%. There is still substantial headroom. There are no new cross-frame decode dependencies.

## Design

After the existing zero-lane screen, sample 128 aligned eight-byte keys. A repeat of a nonzero key allows the exception path. Collisions can suppress a hit but do not create matches. The same inexpensive test is applied at group and frame scale. At group scale retain the old target if all workers can have two jobs under the normal cap. On an incomplete second wave, try approximately 1.8 jobs per worker with existing alignment, size and slot constraints. At frame scale R328 mode 3 remains the fast path for words with little evidence of repetition.

Use a per-region side stream for full 512-byte regions. For at most four nonzero exceptions, emit 256 low bytes and record a count followed by sorted (position, value) pairs. The lane order is reversible. Denser regions remain verbatim with count 255. Keep the short tail intact. The encoder reserves nine bytes per region in its existing frame scratch, checks capacity before stores and packs only if intermediate size is below 7/8 of raw. A separate check requires the final body to beat raw. For mode 7 the minimum length proves all counts must be zero. Drop that table entirely. The trailer includes the original digest, intermediate length and mode/side.

Unpack to the end of the output. Count and validate the records and require the exact computed length before expanding. The mode 6 table copy is bounded by 73,728 bytes. The unread source stays 256 bytes ahead per compact region remaining. AVX2 widening can proceed forwards without destroying unread input. Reject duplicate, descending and zero-value exceptions. Update the original digest every 32 KiB while bytes are cache resident. The packet seal, backend checksum and final digest remain checked. No external dictionary, model or file label is needed.

## Experiments and negative results

- D497 R329-337 tested three boundary offsets and six coarser caps. D498 R338-346 staggered the sizes. Some saved more than 160 KB but every staggered INF arm increased median restore time.
- D499 R347-351 used exception limits 0, 1, 4, 16 and 64 with inline pairs. Four saved 54,569 bytes on INF at 20 and lost all six pack comparisons. Sixty-four increased size. D500 R352-357 detached the pairs, with limits 1, 2 and 4 and optional early rejection. Four saved 67,971 bytes but slowed restore 4.11%.
- D501 R358-362 specialized the lane order and tested early, intermediate and late hashing and forced backend routes. Profile 74 lost 16.18% pack on INF. D502 R363-367 moved the table to the front and expanded forwards. Compared full-pass verification and 8, 32, 128 and 256 KiB streaming checks. D503 R368-373 swept job counts. Arms 1 and 2 are identical controls for the unchanged cap, arms 3-7 use 1.9 through 1.5 jobs per worker.
- D504-506 R374 reduced the average target to 1.8 but regressed both times on longwords, a 290 MiB plus 301 byte synthetic data stream. D507 R375-377 tested gating the group or both group and frame on one or four repeated keys. D508-510 R378 preserved the original longwords stream. The widened Webster panel increased pack time by 7.53%. D511 R379 only protected the last partial job within one rounding quantum. It failed to prevent the regression. D512-517 R380 retained any complete second wave. Webster pack loss dropped to 2.78% in D512. Three additional widened panels in D514 were 1.31% smaller at 20, but pack and restore took 1.38% and 2.58% longer.
- D518 R381 tested omitting empty tables. At 20 workers on widened NCI, Samba, OSDB and Webster, the R380 pack loss of 3.37% turned into a 1.84% gain. OSDB traded 12,711 bytes of savings for speed. D519-525 R382 fixes the choice automatically.

## Controls and integrity

D520 Silesia tar (211,947,520 original bytes) retained the R328 stream fingerprint and size of 67,031,624 at both 1 and 20. Seven other panels were created in RAM by inserting a zero high byte after every byte of individual Silesia members. This is an artificial stress test, separate from the unmodified corpus. These panels became development data during D509-518. Across 257,738,320 expanded bytes, D520 at 20 saved 172,673 bytes (0.56%), 1.17% pack time and 0.91% restore time. Differences vary by member. Dickens restore time rose 11.99% on median paired measurements. No independent real-world generalization beyond the tested sets is established.

D522 kept all 23 general and record controls unchanged, including the four 610 MB baselines and the R297 pixel tests. Summed pack was 0.18% slower and restore 0.04% faster. D519 kept the synthetic longwords stream unchanged at each width, with 1.68% slower median pack at 20. The wide INF subset is useful for diagnostics but overlaps INF and is excluded from totals.

D524 measures fresh processes at 20 workers (warmup plus two rounds). Working-set peaks include original, stream, output, backend and workers. Changes ranged from -1.41 MiB for medium to +2.35 MiB for wide. Mixed INF increased 0.75 MiB. These are observed values, not worst-case bounds.

All 6,984 resident round trips across the full research sweep compare every byte and check the original digest. D519-525 alone include 739 R382 and 739 R328 restorations. D523 verifies 1-to-20 and 20-to-1 reads for five inputs. D521 separately uses guard pages and checks 192 round trips (77 each lane, 38 fallbacks, 26 of the 154 compact cases omit the table). All 3,920 negative tests rejected malformed packets or inner data, including recomputed seals, invalid modes, counts, lengths, positions and digests. D506 and D510 contain earlier guard runs. No claim of exhaustive fault coverage.

## Reproduction

Run python -B report.py with assertions enabled. Each arm line gives job count, bytes saved, then median ms, median paired percent saved and wins for each phase. Total lines report absolute sizes, total ms, percent saved, wins and pair count. Per-arm consistency is audited including warmup, along with available R328 fingerprints. Use python -B reference.py EMPTY_ABSOLUTE_SCRATCH to generate just the adopted headers with Git and the desktop-r298 reference. Enable RouteApi.predict, word and fringe before dispatch in the private harness. The generated headers match the measured ones byte for byte.

For the staged executables, run the Python generator of the same name as the executable with its own fresh absolute directory, then the corresponding PowerShell builder with that directory. Use x64 Visual Studio tools, the same source and Release dependencies as desktop-r298. The command files D<number>.cmd reproduce the individual staged run.cmd files in fresh desktop folders beside AST948Bench1231. For each use the Release FW3Ast.dll and the same DLL as release.dll where listed. The inventory covers staged hashes before line-ending normalization. No host datasets, binaries or device credentials are included. Results depend on the OS file inventory and scheduling.
