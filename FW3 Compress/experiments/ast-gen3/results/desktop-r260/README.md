# AST Gen3 R260-277. Measure file stalls and recover missed recent matches

Baseline 8d71f09. NL Desktop, Core Ultra 7 265K, NTFS and Samsung 990 PRO. Local builds only. No changes to the shipping app, decoder, Gen1, Gen2 or MSI.

## R260. Hold the file writer constant

D443 rotates the three settings three times on two mixtures of three 200 MB files. D444 uses four pairs on the standard medium 1000-file input. Full CLI process wall time, requested width 20. Fresh means the first compression after restoring a new tree with Release. Repeat means compressing the same files immediately afterwards. No forced cache eviction or durability flush. Each archive was compared in full against the Release reference. The restored contents and timestamps were checked. The mixed layouts have separate per-run references.

The R260 diagnostic build keeps the R254 writer in every arm. Arm 254 has the usual opener. Arm 255 also pre-opens on small groups of large files. Arm 258 adds R257 page probes to that opener but discards their advice for the writer. Per-entry events for the first 16 indices record size, open start/end, probe start/end, demand/taken and pages. Reopening a slot can replace its previous event. These are summed intervals per pack, not additive parts of wall time.

* D443 fresh mean demand-to-taken fell from 16.034 to 4.018 ms with earlier opens. Whole-process first time fell 4.41% in total, with only three wins in six pairs. Repeat time rose 4.44%.
* Adding samples cost 0.060 ms fresh and 0.043 ms repeat on average. On D444 it cost 0.060 and 0.052 ms. No measured sample interval overlapped a wait for its slot. Total first time rose 3.11% on D443 but fell 0.89% on D444. These measurements do not explain the previous first-pass loss on medium by direct blocking on sample reads. Indirect effects and system variability remain possible.

## R261. Keep the first 64 KiB

Cache the prefix before publishing each eligible slot, sample pages at 16 and 48 KiB, then serve those bytes again without rereading. D445 confirmed direct output on all eight observed passes. D446 compared a clean build to R257 in reversed pairs over four three-file layouts. First time rose from 1546.648 to 1623.333 ms in total (+4.96%). Repeat rose from 1407.200 to 1462.175 ms (+3.91%). Only 3/8 wins each, with more CPU time. Reject. The sample locations and prefix reuse changed together.

## R262-267. Recent-distance match recovery

D447-459 run on resident bytes. Compression includes planning, preprocessing, encoding, framing and publication. Input loading, application metadata, filesystem operations, memory poisoning, fingerprinting and verification are outside the timers. Each warmup and timed run restores via the Release decoder and compares the entire output to the original. A pair is one run of each arm in the same round on the same input. Time savings are medians of 100 times one minus candidate/control within those pairs unless marked total. The peak working set is cumulative across the process, including input, output and comparison buffers. It cannot isolate per-arm peak memory.

D447 rotates six variants on medium at width 20 for six measured rounds. D448 reverses the candidate order at width one for three. Numbers below are savings against the control within that run. The common denominator is 220895009 stream bytes. A negative time saving means slower.

| Candidate | Additional work after a failed recent +2 and both table misses | Bytes saved | Pack 1 | Pack 20 |
| --- | --- | ---: | ---: | ---: |
| R262 | Common XOR mask for isolated +3 or +4 quartets on initial probes | 191009 | -0.28% | -1.19% |
| R263 | Check next slot pair for longer hits first | 177575 | -0.22% | -1.92% |
| R264 | R262 also on continuation probes | 269012 | -0.77% | -1.06% |
| R265 | R264 within first 32 literal bytes on continuation | 262097 | -0.96% | -1.51% |
| R266 | R264 with R263 lookahead | 287697 | -1.92% | -2.44% |

D449 checks R262, R264 and R266 on five other panels. R264 saves bytes on all five. R266 loses 3.87% on native images and 2.14% on libraries. R267 combines R264 with the R230 bounded backward scan and reuses the full 64-bit XOR for recent-match extension. No trial dispatch remains. D450/451 use separate encoder pools and reproduce R264 fingerprints. On medium R267 saves 0.56% parallel and 0.49% serial, but parallel libraries and drivers take 2.69% and 2.15% longer. Do not adopt these parser changes.

## R268-273. Order work by estimated cost

D452 keeps R267 and compares the entire stream byte for byte across six arms. Arm 0 uses R243. R268 discounts borrowed bytes. R269 also bins high-nibble spread. R270 uses eight 128-byte samples per job. The occupancy of 64 hash bins for 32 four-byte words in each sample estimates repetition, with an additional count of low-byte patterns. Concentrated and very sparse data are often cheaper to process. Rank the remaining bytes by a coarse multiplier, without using sample matches as references. R271 also runs group planning on the already independent scan tasks. R272 only parallelizes the plans. The latter alone took 0.90% longer on medium. R271 saved 2.39% there, winning 6/6 pairs.

D453 repeats R270 and R271 with the Release encoder and full stream comparison. R271 saves 2.03% on medium and 5.09% on libraries. It also takes 1.00% longer on programs and 0.66% longer on hard. D454 tests R273 combining R267 with R271 against R243 plus Release. The joint change saves 269012 bytes and 1.22% on medium but takes 3.87% longer on drivers and 2.37% longer on hard. Reject the combination.

## R274-276. Limit the new queue to large parallel windows

R274 keeps the original Release encoder and limits R271 to inputs where R243 selected a depth of four. D455 tests ten alternating pairs per workload. Four-group inputs saved 2.00% in total (44/60 pairs). The 32-bit DLL set was new to this experiment. The reverse alphabetical library slice can overlap the forward slice. Fonts reached only depth three, so both arms ran the same method and still differed by 1.81% in paired median time.

R275 replaces the benchmark switch with an explicit per-call argument. D456 reverses the starting order and the six active workload positions. Active compression saved 1.49% in total (48/72 pairs). Hard and random used their identical default paths. D457 with eight workers took 0.15% longer across 24 pairs. R276 therefore requires both depth four and at least 16 workers. No change to the stream layout, planned boundaries, references, number of codec workers or decoder. No filesystem scheduling change.

D458 tests six workloads at each width. At 16 workers the total gain was 0.25%, median -0.06%, wins 24/48. At 20 the total gain was 1.69%, median 1.99%, wins 38/48. R277 raises the minimum to 20. This threshold is provisional. Only 20 workers have been validated on the enabled side.

## R277. Adopt for Gen3 resident research

D459 uses the final implementation with reversed workload order and starts with the control. Compared to R243, 20 workers, ten pairs each. Savings are paired medians, so they can differ from ratios of the separate time medians.

| Workload | Control ms | R277 ms | Savings | Wins | Stream bytes |
| --- | ---: | ---: | ---: | ---: | ---: |
| Medium | 112.030 | 111.060 | 0.75% | 7/10 | 220895009 |
| System libraries | 54.533 | 51.940 | 3.48% | 10/10 | 90616051 |
| Easy | 37.006 | 35.639 | 4.02% | 9/10 | 50816646 |
| .NET native images | 47.433 | 46.146 | 3.28% | 9/10 | 81435350 |
| SysWOW64 libraries | 52.314 | 50.923 | 2.75% | 9/10 | 102772615 |
| System libraries, reverse | 48.397 | 49.480 | -2.19% | 2/10 | 91408423 |

Total compression fell from 3527.777 to 3462.024 ms (1.86%, 46/60). Restore time rose 0.12% in total. D455, D456, D458 and D459 share the same active policy at width 20 on these six inputs, including identical stream sizes and fingerprints, with different harness revisions. Together compression fell from 14119.492 to 13872.032 ms (1.75%, 176/240), and restoration was within 0.04%. The reverse library slice lost 0.47% by paired median (16/40). These are repeated observations on one desktop. Do not extrapolate to other CPUs or to elapsed application time. Investigate rank prediction errors in the final jobs of the reverse library slice before changing the model.

All R277 compressed streams matched the R243 control byte for byte and restored identically. Across D447-459 the Release decoder checked 1442 resident round trips including warmups. D443-446 have 92 CLI compression records. Keep R254 and R257 for file workloads. No change to shipped code.

## Reproduction

Use the source at the baseline and existing Release dependencies. Run python -B report.py here with assertions enabled. The raw CSVs include trial -1 for warmup. Inventory SHA-256 values describe staged files before source-control line-ending conversion. Every D-number command file ran as run.cmd in a fresh matching Gen3D folder alongside AST948Bench1231 on the desktop. Use unused numbers and adjust output paths for replay.

* D443/444 use cost.ps1, D445 prefixlog.ps1, D446 prefix.ps1 and the R257 match.ps1 build as ref.exe. Use the Release application as fw3.exe, the desktop-r212 archive comparison and supporting binaries in inventory.txt. The file jobs save trace.csv, archives.txt, layout.txt and meters.csv where present, archived here as .csv, .sha256, .layout and .events. The 610 MB panel is the unmodified baseline from the earlier runs.
* D447-449 use dll.ps1 with empty Extra and quart.py as Patch, plus bench.py and bench.ps1. D450/451 use fused.py as Patch in a new scratch build, then plain.py and plain.ps1. Use the same clean DLL for D452 and D454. The decoder is always the Release DLL as release.dll. All other resident runs use Release for both DLLs. Select the x64 Visual Studio tools and LLVM configuration used to build the reference.
* For D452/453, D454, D455, D456/457, D458 and D459 the builders are rank, joined, guard, final, bounded and reference respectively. Generate bench.cpp and plain.cpp first. Run the named Python generator with an empty absolute scratch directory, then its PowerShell builder with the same directory. The local copies of stream headers are required and take precedence over the checkout. Sources in D455 onwards include SysWOW64 DLLs (wow), a reverse sorted System32 DLL slice (late) and lowercase .ttf files under Windows Fonts. The input fingerprints identify the actual samples. Only the two DLLs, the named benchmark executable and the matching command file are needed per resident job. No data files are included.
