# AST Gen3 R383-416. Reusing the previous group's match index

**R416 adopted for private resident research on R382.** The [patch](R416.patch) touches seven research headers. The app, MSI and all three production trees are unchanged. Only this private reader understands the new packet kinds 15 and 16. No claim of disk speed, general archive compatibility or a win on Silesia.

## Decision

The normal 610,000,000-byte medium panel saved 2,606,604 bytes (1.18% of the R382 stream). Restore won all 18 paired runs. Pack lost 14 of 18. Accept the size and restore trade for this research path. Improving pack without losing these references remains open.

NL Desktop, Core Ultra 7 265K, Windows x64, 20 workers. D535 and D542 use chosen.exe, the same Release backend and a separately loaded copy for reading. Arm 0 selects R382 behavior in the same executable, arm 1 enables history. One warm pair per input and process, 6 then 12 alternating measured pairs, opposite initial arms. No timing exclusions. Includes planning, compression, stream framing and publication, or full resident decoding. Excludes input assembly, allocation of original/stream/output arrays, pool startup, output prefill and final byte comparison. Complete stream sizes include headers, references and integrity checks. No external dictionary.

| Panel | R382 bytes | R416 bytes | Median pack ms | Median restore ms | Pack time delta, sums | Restore time delta, sums |
|---|---:|---:|---:|---:|---:|---:|
| medium | 220,895,009 | 218,288,405 | 110.954 -> 112.266 | 57.454 -> 53.196 | +1.24% | -7.62% |
| simulated history | 108,730,912 | 86,443,025 | 68.713 -> 64.807 | 29.567 -> 28.514 | -6.90% | -2.38% |

D537 has 22 other panels including easy, hard, random, Silesia tar, installed binaries, text, fonts and images. Every control retained its size and wire fingerprint. Pack and restore total times across the 88 control pairs changed +0.18% and -0.45% respectively. For all 23 panels, taking the mean over all measured runs for each panel and summing once per panel, bytes fell 0.112%, pack rose 0.34% and restore fell 1.67%. These inputs include overlapping data. This is a descriptive result on one host. Silesia stayed at 67,031,624 bytes.

D535 sensitivity checks use six pairs each. Rotating medium by 37 MiB saved 1,401,568 bytes and reversing its full 1 MiB chunks saved 2,160,752 bytes. At 20 workers these cost 1.40% and 4.13% pack time by median paired change. At 8 workers the original medium cost 2.88% pack and 0.58% restore. The wire fingerprints agreed between widths 8 and 20 on all five inputs. Width 1 (D536) keeps the prior path. [panels.inc](panels.inc) also builds five 80 MiB groups from installed managed binaries with deliberate shifted copies between and within groups, and a separate three-group split case with within-group copies. The history scenario exercises adjacent windows. Its 20.50% saving is synthetic. Split gave no size gain. These sensitivity cases are excluded from the 23 panels.

D541 separate process peaks in bytes include original, output, stream, backend and worker allocations (warmup plus two rounds). Medium 2,432,708,608 -> 2,430,107,648. History 1,763,368,960 -> 1,723,498,496. Silesia 922,935,296 -> 930,549,760. Single process samples cannot establish memory savings.

## Design and discarded alternatives

- D526 (R383) samples every 64th source byte position and tests all possible target starts for disjoint exact matches of at least 128 bytes. The single-slot table can miss matches. The scan can use old aliases and cross source job boundaries. Its matched byte counts measure opportunity, not stream savings.
- D527-528 (R384-389) relax filters, try residual word transforms, denser probes and wider keys. D527 arms 4-6 are invalid diagnostics because they compared a mixed key to original bytes. Ignore them. scan.py corrects the hash and D528 reruns those arms. Broader scanning cost too much for its gains.
- D529-530 (R390-395) rebuild a sparse index over the preceding 80 MiB for each eligible group. Arm 4 was skipped. Larger gains on hard came at high pack cost. D530 is diagnostic. Its trace omitted record separators, so recover.py splits at 15 commas and the single-digit next arm. report.py checks size differences against D529.
- D531 (R396-401) instead moves a populated 512 KiB Scout table from the cohort with the greatest detected within-group matches, requiring at least 1 MiB. Both adjacent groups must qualify. The previous group's immutable source and offsets suffice, including across window swaps. No extra scan to build an index. D532 (R402-405) mixed local and prior references in one job, yielding modest extra savings at greater complexity. D533 (R406-410) changed relative queue weights without recovering pack time.
- D534 (R411-415) tries sparse initial probes that switch to dense after a hit. R416 fixes arm 2 at stride 1021 then 263 after the first accepted match. Full exact comparisons extend both ways. At most 16 spans, each at least 4 KiB and together at least 64 KiB, must beat the existing local references by covered length. At least 128 KiB remains for the residual. A decoded group is complete before any of its bytes are borrowed. Readers lacking the prior resident output reject these references.
- D538 explores writable residual buffers and higher minimum gains. Timing varied across layouts and larger thresholds lost savings. No change to R416. Future work should separate cost of missed probes, residual compression and uneven worker completion on inputs with a qualifying table.

## Verification and replay

D535-537 and D540-542 cover 233 R416 and 233 control restorations including warmups. D540 reads width 1 with 20 workers and vice versa for medium and simulated history. Across all timing runs 1,672 restorations compared every byte and checked that the source digest was unchanged. D539 separately placed inputs, previous bytes, packets and outputs against inaccessible pages. It verified 32 valid restores and rejected 292 missing, altered, truncated or malformed inputs, including resealed references with invalid offsets, counts and lengths. This is targeted fault coverage.

Run python -B report.py with assertions enabled. Positive percentages in the script mean time saved. Per-arm lines give jobs, bytes saved, then median milliseconds, median paired percent saved and wins per phase. Use python -B reference.py with a fresh absolute directory to replay R382 and the selected patch. The 12 resulting headers matched the measured build byte for byte. The research caller enables predict, word, fringe and history as in chosen.py.

For each staged executable, run its same-named Python generator with a separate fresh absolute directory, then its PowerShell builder on that directory. Use the same x64 Release dependencies as desktop-r329. D<number>.cmd represents the staged run.cmd in a separate folder beside AST948Bench1231. Use FW3Ast.dll and where listed an identical release.dll from the Release build. inventory.txt records SHA-256 before text normalization. No binaries, input data or machine credentials are included.
