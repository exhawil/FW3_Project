# Gen3 R193-199. Reducing speculative handle retention

Research parent 0e36775. NL Desktop, Core Ultra 7 265K, Windows NTFS on a Samsung 990 PRO. Same installed-version 1.1.80 writer produces the fixed input archives and restores a separate tree before every comparison arm. All tests at 20 requested workers except the safety checks. No cache reset. Time from CLI launch until exit. One fresh and one immediately repeated pack per tree. Verification after both timings. The Gen3 codec, bytes on disk, Gen1/2, shipping build and MSI are unchanged.

## Why a second open?

R192 overlaps first access with packing but can retain most of its 1024-entry window. Cutting lookahead to 64 entries also removes most overlap. A speculative open need not keep every handle alive. Test whether releasing the handle and opening the file again just before reading preserves the gain. Use the existing sharing and path checks on both opens.

D328 and D329 screened variants in common binaries. One pass per arm over four 610 MB panels. The 192 labels in these two screens use control branches, not the clean reference used in later pairs. The columns sum CLI milliseconds over the four panels. Peak is the largest sampled process handle count across both passes.

| Run | Arm | First ms | Repeat ms | Peak handles |
| --- | --- | ---: | ---: | ---: |
| D328 | R192 control | 1690.10 | 949.57 | 1191 |
| D328 | R193 shorten window to 64 | 2188.09 | 994.44 | 253 |
| D328 | R194 release and reopen | 1695.74 | 1061.26 | 203 |
| D328 | R195 read up to 16 MiB of small inputs early | 1653.36 | 990.11 | 206 |
| D329 | R192 control | 1697.77 | 990.32 | 1184 |
| D329 | R196 reopen with version check | 1759.09 | 953.69 | 212 |
| D329 | R197 also stop early for fast opens | 1679.72 | 1036.93 | 210 |

R195 could commit bytes read well before consumption even after an edit. It also carried extra staging memory and a copy. R194 alone never established whether it reopened the same file. Discard both policies. R196 adds handle-derived identity, size, last-write and change timestamps. R197 stops issuing speculative opens after 16 fast completions with no observed open exceeding 250 microseconds. This threshold is a heuristic, not a universal device property.

## R198 implementation

[candidate.py](candidate.py) creates a private C++ tree from R192. In each eligible window keep up to 32 handles preferentially for the first eight positions and files over 128 KiB. A demand worker arriving while a producer is opening requests direct handoff. A racing late request is still safe and follows the reopen path. Normal foreground handles, active background requests, in-flight handoffs, spanning files, the CLI, and thread pool add to this count. It is not a cap on process handles.

For an early close, record the version while the original handle is held. Reopen and compare before reading, reject disagreement, and hold the consuming handle across spanning reads. No speculative payload cache. On Windows the checks use volume serial, file index, length, last-write time and change time. These are metadata checks, not a whole-tree snapshot or an atomic guarantee against all modifications. Only paths released and reopened get the new comparison. The POSIX version is untested. Remote volumes, uncommon filesystems, device filters, and longer-running sessions still require validation.

## D330-334. R198 and a limitation

Against an independently rebuilt R192, R198 reduced the maximum observed handle count from 1186 to 209 across 16 fresh pairs. Total first elapsed was down 0.73% (9/16 wins), repeat down 0.16% (9/16 wins). The hard repeat regressed 5.28% and lost 4/4. A separate 118-file Windows library layout reduced peak handle use much less, from 259 to 218. First pack regressed 6.01% and repeat regressed 7.63%. Rechecking files in low-pressure windows was hard to justify.

D331 [safety log](safety.txt) passed the mutation checks. Its last archive comparison failed because the harness restored individual files but left the parent directory timestamp changed after renames. [Checking the same tree](parent.ps1) showed that Release reproduced the new archive and restoring only that directory's timestamp restored the original exact archive. See [parent ticks and comparisons](parent.txt). D333 used [the corrected script](check.ps1) in a new directory and passed end to end, see [check.txt](check.txt).

## R199. Apply the extra work only under handle pressure

[budget.py](budget.py) keeps the R192 policy for windows containing up to eight files per requested open lane, bounded to 24 lanes. Directories do not consume the allowance. For larger windows apply R198, including its early exit when opens are fast. This heuristic concerns pressure within each 1024-entry lookahead window, not total process handles or free system handles. The 118-file layout prompted this change, so the retest is a regression check rather than an independent validation set.

D334/D335 used 118 Windows libraries (327,253,520 bytes). R199 vs R192 in D335 saved 2.84% in sum on first pack (3/4 wins) and 9.01% on repeat (4/4). Both keep the same handles under this load. Treat these timing differences as inconclusive. Maximum sampled handles were 275 vs 259 fresh, 254 vs 235 repeat. All 16 D335 archives matched the control byte for byte.

## D336 and D338. R199 vs R192

Adopt R199 as the low-handle Gen3 research reference only. Keep R192 as the speed reference and R169 as the restore reference. Four pairs per 1,000-file panel (610,000,000 bytes), with the order reversed in D338. Positive savings favor R199. Elapsed values below sum each arm over the pairs. All 64 timed archives matched the fixed reference byte for byte. The 32 restored source trees also passed comparison.

| Panel | First R192 ms | First R199 ms | Saved | Repeat R192 ms | Repeat R199 ms | Saved |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Easy | 2115.42 | 2294.95 | -8.49% | 784.39 | 833.81 | -6.30% |
| Medium | 1768.85 | 1817.33 | -2.74% | 1079.05 | 1053.22 | +2.39% |
| Hard | 1470.56 | 1416.39 | +3.68% | 1087.62 | 1084.34 | +0.30% |
| Random | 1402.28 | 1450.55 | -3.44% | 1097.94 | 1089.81 | +0.74% |
| All | 6757.12 | 6979.23 | -3.29% | 4049.00 | 4061.17 | -0.30% |

The largest sampled process handle count went from 1187 to 216 on the first pack (-81.80%) and from 1173 to 202 on repeat (-82.78%). First-pack median peak handles went from 1055 to 207.5. Peak working set went from 365.58 to 368.55 MiB first and 347.12 to 347.25 MiB repeat. Sampled CPU sums rose from 18.83 to 19.38 seconds first and 15.92 to 16.42 seconds repeat. This trades some time for lower handle pressure, with no demonstrated memory savings. R199 won 7/16 pairs in each pass and the median paired savings were -1.21% and -0.91%. Most of the aggregate first-pack penalty came from the easy panel. Next isolate the cost of reopen and version checks there, while preserving the original change checks. Do not infer a codec-speed change from these I/O measurements.

## Correctness and scope

D337 used the normal R199 build to check blocked sources at two positions, forced termination, recovery and archives at 1, 4, 8, 20 and 32 workers. One interrupted temporary was removed after restart, with no partial final archive. The shipping reader recovered all 1,240 files, timestamps and an empty directory. A separate diagnostic binary compiled from the same source with a single pause after a speculative close allowed the parent to change a disposable file before reopen. An in-place edit with original mtime, a different file with equal size and mtime, deletion and resizing all caused rejection with no published or temporary archive. The parent restored the originals and parent timestamp and the clean build matched the initial archive again. This checks a specific interval. It does not guarantee detection of edits before probing or after consumption. D337 also confirmed that a tree of 159 or 160 files kept its handles, while 161 used early close, with six empty folders excluded from the count. All six boundary archives matched Release. See [recovery](check199.txt) and [boundary](boundary.txt).

## Reproduction

Use current Release dependencies and a separate empty absolute scratch directory under the AST Bench temp root per build. Each .ps1 builder takes the scratch directory argument. Build ref.exe from ../desktop-r184/candidate.ps1 by saving trial.exe from that directory. Use screen.ps1 (D328), probe.ps1 (D329), candidate.ps1 (D330-334) and budget.ps1 (D335-338) for trial.exe. Build the mutation-only gate.exe separately with gate.ps1 for R198 or gate199.ps1 for R199 and rename its trial.exe. The D334/335 verifier uses ../desktop-r184/windows-build.ps1. Stage files in inventory.txt using each D<number>.cmd as run.cmd in the appropriate new Gen3D<number> Transfer directory next to AST948Bench1231. D331 records the failed timestamp restoration and follow-up. D333 and D337 are the corrected safety runs.

Keep trace.csv as D<number>.csv and archives.txt as D<number>.sha256. The test driver uses fc /b on every timed archive after hash comparison. Each pair uses two fresh trees restored by 1.1.80. The repeat is taken before verification. Every launch checks each tree with the separate byte and timestamp comparison executable. Screening and paired results use the same D299 archive hashes on the four standard panels. Run report.py for order checks, medians, median paired reductions, elapsed sums, reduction by sum, paired median peak growth in MiB and win counts. Peak working set, handle count and cumulative CPU were sampled from the process every 5 ms while waiting, so short peaks and the final CPU increment may be missed.

Two builds in separate directories gave the same .text digests for each clean candidate. The PE raw section SHA-256 values follow.

| Generation 3 | SHA-256 |
| --- | --- |
| R192 | 22a7da17ec95c1f939c96da23d3747ae4cea38c4b7431cf498e8beea1e560a25 |
| R198 | 158e0d451c9855bc78fed1f84a5e8730c09793fc70035242dc9b195cc7c159a3 |
| R199 | 37f35e8b9446ffc37459b52ee73e4711eb82c81e7799df90978516ebd2f06275 |
