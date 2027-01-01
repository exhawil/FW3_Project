# Gen3 R144-149. Direct packets in private resident output

Base b8e07bb. NL Desktop (Core Ultra 7 265K), x64 AVX2, using the installed Release build's codec DLL. Start with [R140 and R137](../desktop-r135/README.md). Only the RAM encoder changes. All byte counts include the stream header, tables, integrity fields, packet data and footer. The joined memory streams have no filesystem catalog. Nothing here measures file I/O, changes the R143 file reader or updates the MSI.

## Where the bandwidth went

R140 borrows immutable source but the sparse path still stores bytes while computing the digest and probing for repeats. A separate writer copies the packets to the variable-length output in order. A 610 MB random input therefore takes two payload writes plus a second payload read even when every packet is stored.

* R144 computes an exclusive slice for each encoded packet after the group barrier. Have existing workers fill these slices in parallel. No preceding packet holds the staging slots after publication.
* R145 uses streaming AVX2 stores on aligned cache lines of large output spans. Edges use bounded copies, with an sfence before returning.
* R146 preserves the sparse detector and digest but suppresses intermediate stores in the initial flat-data pass. After a repeated key the ordinary parser still runs from the beginning. When the resulting kind is Direct, only the 20-byte header must be present in packet staging. Publish the rest from the original immutable bytes. Links and nonresident paths never request deferred data.
* R147 predicts the offsets of a prefix of potential Direct packets by summing uncompressed lengths plus headers, excluding aliases. Reserve no speculative span outside the destination. On a successful flat pass store and hash in one traversal straight into that private span. A worker records its address only on success. Once actual packet lengths are available, use those bytes only for a Direct record at the exact final address. Refill displaced bodies from immutable input, never from other speculative spans. Clear unused speculative tail bytes.
* R148 handles groups with all predictions confirmed by writing only their headers after the encoder barrier. With one codec worker, after the first group requiring any fallback, return to R140's overlapping writer for all subsequent groups. This is a per-call decision and does not change the format. R149 also hands that first mixed group's output to the asynchronous writer. It snapshots the descriptors, keeps the input live and releases each staging slot through the existing fence.

**Contract.** The output is exclusive scratch space up to the supplied capacity. It may be modified beyond the final returned length. Only publish the returned prefix after success. Discard private output on any exception. Source bytes must be immutable and disjoint from the entire destination. The speculative path is unsuitable for a shared or externally visible mapping.

## Measurements

Each executable loads the input before timing, warms once per launch, compares every restored byte and records the compressed byte count and XXH3 checksum. Two process orders, pairing by order and iteration. Report median elapsed milliseconds for each arm and median percentage changes over individual pairs. A positive change means slower. The worker count refers to codec lanes. The planner and R140's writer can use additional threads. These are whole in-memory calls, excluding input loading, output allocation, clearing the restore target and post-run verification.

[D283](screen.csv) screened 20 workers. On random, parallel copying alone cut paired time by 19.31%, streaming stores by 19.91%, and deferred stores by 46.42%, all relative to R140. Medium varied from +1.73% through -3.66%. [D284](versus.csv) confirmed R147 reduced random pack time by 61.88% at 20 workers and 25.09% at one worker. Single-worker hard packing regressed 9.25%, losing all six pairs. This motivated R148.

### D286. R148 compared with R140

[160 full round trips](confirm.csv), eight timed pairs per row. Identical stream lengths and hashes throughout each panel. Decoder code paths were not deliberately optimized. Unpack timing changes include code layout and scheduling variation.

| Panel | Workers | Bytes | Pack ms R140 / R148 | Pack change | Wins | Restore ms R140 / R148 | Restore change |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Easy | 1 | 50,816,646 | 494.80 / 492.87 | -0.18% | 5 | 199.05 / 197.91 | -0.31% |
| Medium | 1 | 220,895,009 | 1331.11 / 1320.35 | -0.85% | 5 | 484.67 / 478.63 | -1.06% |
| Hard | 1 | 591,907,956 | 187.00 / 189.37 | +1.68% | 4 | 77.09 / 75.56 | -2.89% |
| Random | 1 | 610,003,624 | 88.16 / 66.36 | -24.43% | 8 | 32.35 / 32.37 | -0.59% |
| Easy | 20 | 50,816,646 | 45.45 / 45.08 | -2.22% | 5 | 25.56 / 26.01 | -0.88% |
| Medium | 20 | 220,895,009 | 134.31 / 132.49 | -1.24% | 6 | 58.64 / 59.28 | +0.53% |
| Hard | 20 | 591,907,956 | 64.87 / 61.33 | -5.63% | 8 | 28.21 / 28.56 | +2.43% |
| Random | 20 | 610,003,624 | 49.49 / 18.40 | -63.01% | 8 | 18.30 / 18.60 | +0.89% |

### D287. Other layouts

[system.cpp](system.cpp) builds a separate 256 MiB stream of raw DEFLATE payloads using libdeflate level 1 over Windows system DLLs. Insert 96 MiB of plain bytes from a disjoint DLL subset at 112 MiB for a second 352 MiB workload. This is a different construction, with no guarantee that underlying files never appeared in prior work. [80 calls](held.csv) matched source and produced matching lengths and hashes. At 20 lanes the paired gains were 10.46% (8/8) and 3.50% (7/8). Median process high-water working sets including the corpus generator, input and output buffers changed from 1309.57 to 1293.18 MiB and 1710.04 to 1692.35 MiB. At one lane the times increased by 3.49% and 1.52% respectively with similar peak memory. The very large random gain does not generalize to all compressed data.

### D288. Is an asynchronous handoff worth keeping?

[Single-worker repeat](serial.csv) and [the two system-derived inputs](serial-system.csv), with R140, R148 and R149. R148/R149 paired changes on hard were +0.71%/-0.28%, random -23.34%/-23.77%, DEFLATE +3.73%/+2.54%, mixed +0.80%/+0.88%. Both candidates won all ten random comparisons. The extra descriptor handoff did not eliminate the DEFLATE cost, and the small differences on mixed and hard do not justify another ownership transition.

## Decision and validation

Adopt **R148** for resident Gen3 compression research. Keep the honest single-lane costs above. No compression ratio gain, Silesia rerun, or speed claim for the installed app. The next ratio work should target genuinely compressible data. Forcing a Direct packet without the full sparse detector could discard useful matches and would invalidate these equivalence measurements.

* [D286 guard tests](check148.txt) use the R135 suite for guarded source and destination, read-only inputs, damaged packets, aliases, exact capacity, overlap, small and multi-group lengths. R148 passed 64 restores and rejected 4,910 negative cases.
* [D287 placement tests](mix148.txt) compare complete packet bytes with the regular non-deferred path. Test 1, 4 and 20 workers, aliases, unaligned destinations, an early unexpected compressible island, exact and excess space, a group boundary, and 96 short buffers. All 72 comparisons passed. 36 trials exercised clearing more than 1 KiB of spare space. Tests check canaries both sides of the accessible target. A failed call can leave partial data in the private allocation.
* D282 first ran the R146 guard tests. D284 repeated these with R140 and R147. D285 tested mixed placement under R146 and R147. D288 repeated both suites on R149. All passed. These tests do not constitute a proof for every input or worker interleaving.

## Reproduce

1. Use the existing Release dependencies, Python, x64 MSVC 2022 and a fresh, existing absolute scratch folder. Run build.ps1 -Scratch <folder> -Arms 140,148 in PowerShell. Omitting Arms builds all candidates. The [source generator](prepare.py) starts from R140, changes only private copies of the headers and uses [publish.inc](publish.inc). The generated encode.hpp, resident.hpp and stream headers must be used together with the same ARM define and include order as the build. The new path requires the RouteBase backend.
2. For each D282-D288 script use its own fresh folder beside AST948Bench1231 on NL Desktop. Copy FW3Ast.dll, the named executables from vN and the corresponding D script. Each script runs once and creates a ResultsGen3D directory with its run number. Input construction for [system](system.cpp) and [placement](mixed.cpp) requires no network or persistent corpus. The former depends on the OS image and generated input hashes are in the CSV files.
3. Run report.py on each CSV. Rows give panel, workers, arm, pair count, bytes, median pack time, median paired change in percent, wins, then the same for unpack, then optionally median process high-water MiB. Raw files retain warmups. See [inventory](inventory.txt) for SHA-256 of each transferred executable and code section. Before cleanup verify.py checked the staged manifest, compared launch scripts and matched executable code sections for R140, R148 and R149 against fresh builds. It takes the scratch parent containing r144/repro and Gen3D282 through Gen3D288, then 288 as the last run number.
