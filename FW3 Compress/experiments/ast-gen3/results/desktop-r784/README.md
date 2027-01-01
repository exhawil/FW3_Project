# AST Gen3 R784-811. Decoder command execution

**Adopt R811 on [R725](../desktop-r688/README.md) for private resident research.** Use [grouped.py](grouped.py) for stream headers and [backend.py](backend.py) for the DLL. One worker uses the simpler nonoverlap loop. In parallel the decoder parses and executes up to 32 commands at a time. Selection depends on the reader pool, without a user setting. No encoder algorithm, archive format, file I/O, generation directory, application or MSI change.

## Combined results

D714 and D715 use matched standalone DLLs without route counters, selectors or timing hooks. The reader entry is selected once on opening the module. Both arm orders alternate. No changes to archive bytes, worker count or disk path.

* At 20 workers, 31 inputs, eight pairs each. 7,208,298,724 original bytes, 2,906,568,557 encoded. Mean sums fell from 385.062 to 377.480 ms (1.97%, 157/248 wins). Median sums fell 383.783 to 376.536 ms. Splitting by starting arm gave 1.90% and 2.04% less time. The 25 groups outside the six screen inputs saved 1.82% (121/200). The four 610 MB groups saved 1.31% combined. Maximum shared-process working set 2,469,761,024 bytes.
* Individual medians at 20 workers. Easy 20.624 to 20.025 ms, medium 39.095 to 37.947, Silesia 10.172 to 9.682, drivers 11.267 to 10.776, fonts 12.229 to 11.708. WinSxS executables 16.639 to 16.418, only 4/8 wins. Same input and stream fingerprint as D673. Hard and random controls together took 0.59% longer. Some submillisecond inputs regressed, including eng at 0.686 to 0.859 ms and unseen at 0.240 to 0.282 ms. The measured gain does not apply to every input.
* At one worker, 12 inputs and four pairs per group. 1862.647 to 1800.843 ms (3.32%, 47/48). Six outside development saved 3.56%, 24/24. Starting-arm splits saved 3.43% and 3.21%. Maximum shared working set 2,074,701,824 bytes. Single medians fell for every input. Medium 409.412 to 391.837 ms. Silesia 112.635 to 109.059 ms.
* D713. Both entries separately passed the 239-case frame test against R725. Across both runs, 1912 exact restores, 2390 rejections and no change in wire bytes. D716 sampled 672 additional cases near boundaries from 4096 through 131071 bytes, with 4032 exact restores, 3360 header/truncation rejections and 2688 rejected bit changes. This includes switching entries on the same thread and checking valid data after errors. It does not exhaust all possible damaged streams. Final DLL size 3,232,768 bytes vs 3,228,160 for the baseline.

D717 repeats encoding and decoding with independent pools, including a warmup and six measured pairs per input. It compares full archive bytes with the first run and every restored byte to the input. Across ten inputs, 3,804,493,704 bytes became 1,848,281,310 bytes on both builds. Restore fell from 179.086 to 177.740 ms (0.75%, 39/60). Four inputs outside development instead took 0.11% longer. Encoding took 442.306 vs 443.735 ms (0.32% longer, 30/60). No demonstrated compression speedup. On the four standard inputs alone the times were 223.071 to 224.267 ms for encoding, 101.140 to 100.590 ms for restoration. This run has separate pools and fresh packing before every restore. The gain is smaller than the repeated-reader test, with no evidence attributing the difference to a specific hardware effect.

The next priority is encoder speed on medium data. Measure how much time goes to the command writer vs parsing on the same frames, and test changes against full pack/restore pairs as well as isolated stages.

## Protocol

NL Desktop, Core Ultra 7 265K, Windows x64. One pinned logical processor or 20 workers. These tests restore resident Gen3 archives including the scheduler, dependencies, copies, built-in checks and synchronization. Input loading, file I/O, launch, pool initialization, clearing output and independent byte comparison are outside the timers. Windows groups can share files. No change to the zstd benchmark reference.

D698-705, D707-708 and any paired-reader runs pack once with a fixed writer. The pack column repeats the same observation. Rotate reader order per round after one warmup per arm, compare the full output to input and recheck input and wire fingerprints after each restore. The driver uses the same workers across alternative readers. For separate DLLs each worker has distinct decoder contexts, selected before dispatch. Peak working set includes all arms and resident buffers. Only the whole driver repacks and checks binary archive equality between independent arms in every timed round. The checks themselves are untimed.

Each input time is the median. Aggregate times sum the arithmetic mean for each input and report the ratio of these sums. Wins count paired wall times within each round. Small differences are sensitive to code placement, caches and background activity. Do not equate these measurements with installed application throughput.

## Screens

* R784 D696. Ten inputs, one verified decode each, 115,256,205 commands. Collect the marginal and joint distributions of literal length, match length, rank, distance and overlap, including the fraction of commands fulfilling several fast-path conditions. The private decoder saw nonoverlapping sources in 98.3-99.6% of commands. On medium, 89.2% of commands produce at most 32 bytes in total. Recent distance use ranged from 5.5% on raster to 52.7% on managed code.
* R785-792 D697-699. Evaluate specialized short copies, position counters, merged slack checks and a nonoverlap condition. Guarded at either end for all eight arms. 654474 valid and 1882624 invalid cases each. The best screen arm (8) saved 0.88% at 20 workers over six inputs and 3.40% at one, winning 24/24 single worker pairs.
* R793-800 D700-701. Compress each decoded record in memory from 12 to 8 bytes by packing two 20-bit lengths and one 24-bit rank/distance in three orders. Detect overflow before execution. Try five 12-byte layouts, including the original order as an extra control. Best compact arm saved 0.61% at 20 workers but lost 2.76% at one. The best 12-byte reorder saved 0.64% at 20 workers and lost 10/12 single-worker pairs. Reject.
* R801 D702-703. Compile the nonoverlap version separately with no runtime selector. Keep the 32-byte literal stride, 32 or 64 initial match bytes and three-rank history. Replace five moving pointers/counters with logical input and output positions. Check distance against available prefix plus the current literal range. Allow speculative copies only when both buffers have room and the actual match does not overlap. Use memmove on speculative match chunks and the bounded scatter fallback for overlapping matches. D702 and D703 used the usual route counters in both builds. Saved 1.10% across 22 inputs at 20 workers (135/220) and 4.19% across 12 at one (70/72).
* R802-809 D704-705. Decode and drain groups of 32 through 4096 commands instead of materializing the whole block, carrying history and both positions between groups. The 32-command arm saved 2.43% vs the original at 20 workers and 2.15% at one. The screens include the R801 loop change, so they do not estimate the incremental effect.

## Independent R801 confirmation

D706-709 have no route counter or test selector in either DLL. Only range-rank.hpp differs in the decoder research tree. All 12 stream headers in the readers matched the R725 replay. D707 reversed the original 22 inputs and initial arm order from D702, then tested 8 others. D708 also reversed both orders vs D703.

| Set | Workers | Inputs | Pairs per input | R725 sum ms | R801 sum ms | Time saved | Wins |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| D707 | 20 | 30 | 10 | 366.365 | 363.691 | 0.73% | 174/300 |
| D707 outside six development inputs | 20 | 24 | 10 | 252.792 | 250.342 | 0.97% | 137/240 |
| D707 additional eight | 20 | 8 | 10 | 74.690 | 73.807 | 1.18% | 47/80 |
| D708 | 1 | 12 | 5 | 1869.444 | 1788.171 | 4.35% | 58/60 |
| D708 outside six | 1 | 6 | 5 | 811.881 | 777.256 | 4.26% | 30/30 |
| D709 synthetic | 20 | 4 | 5 | 34.528 | 33.812 | 2.08% | 13/20 |
| D709 synthetic | 1 | 4 | 5 | 222.604 | 216.457 | 2.76% | 16/20 |

The D707 streams contain 6,939,854,542 original bytes and 2,787,261,452 encoded bytes, with fingerprints preserved across arms. D707 sums of medians fell from 364.821 to 362.242 ms. Splitting pairs by initial reader gives 0.70% and 0.76% less time. D708 order splits saved 4.11% and 4.71%. Peak shared-process working sets were 2,474,770,432 and 2,074,939,392 bytes respectively. These peaks include all buffers. Each DLL was 3,228,160 bytes.

The parallel gain is modest and nonuniform. Raster median regressed 1.67% then 2.34%. Medium changed from 38.790 to 38.816 ms on D707 but improved from 406.225 to 385.346 ms at one worker. Silesia (original) changed from 10.263 to 10.079 ms at 20 and 111.732 to 105.761 ms at one. D709 used 192 MiB per input, dense short symbols, pure periodic data or short/long repetitions with random substitutions. Periodic median slowed 0.73% at one worker.

D706 repeated both guarded ends on the standalone loop with 654474 valid and 1882624 invalid command cases. The final DLL pair also passed 239 protected-end frames from 131072 through 4194304 bytes. Both writers produced identical bytes, 956 restores matched, and 1195 truncated or damaged frames were rejected.

## Streaming R810 and combined R811

R810 keeps a 32-record array and alternates entropy reading and execution, retaining both lane states. Complete pairs drain before reading the next batch. At most three last symbols require the tail logic. Do not publish output until command count, bit exhaustion, state, lengths and integrity checks pass. D710 passed the 239-case frame guard against R725. D711 compared R810 to R801 on exactly the same twelve inputs, five pairs each per worker count. At 20 workers the sum fell 193.491 to 189.682 ms (1.97%, 42/60), but at one it rose 1796.422 to 1816.528 ms (1.12%, 8/60). D712 independently compared R725 to R810 at 20 workers. The 30-input sum fell 367.416 to 358.758 ms (2.36%, 170/240). Do not add that gain to R801.

R811 selects the reader at pool construction. The single-worker reader keeps the complete command list. The parallel entry sets the per-thread batch path during the call and restores the previous flag on return, including decode failure. It reuses the first 32 records of the same workspace. No reduction of the allocated scratch size is claimed. An initial generator assertion matched a comment about rank selection and aborted before build. Narrowed that check to the actual selector and test export.

## Replay

Run python -B report.py with assertions enabled alongside the earlier research results. Use [reference.py](reference.py) for R725 and [grouped.py](grouped.py) for R811, each in a fresh directory. Use [dll.ps1](dll.ps1) with an absolute scratch folder, LLVM directory, vcvars64.bat, an empty extra-definition string and [backend.py](backend.py) for the selected backend. This applies the R650 changes to a scratch tree first. No final comparison requires the untracked R726 experiments.

Generate each executable with its Python generator and run the matching PowerShell builder with the same new absolute scratch directory. Use sibling scratch folders named tiny for safety and simple for bound, containing the generated backend source. Stage in separate Gen3D directories beside the desktop baseline hierarchy. D*.cmd records each invocation and inventory.txt lists hashes at staging, before script line-ending normalization. No corpus or executables included.

* D696 uses hist.py, D698-699 tiny.py, D700-701 records.py, D704-705 batch.py. Supply /DROUTE_METER and duplicate FW3Ast.dll to release.dll. D697 only needs safety.exe.
* D702-703 use prior.py twice as FW3Ast.dll and release.dll and simple.py as candidate.dll with /DROUTE_METER on both builds. D707-709 repeat that arrangement without the definition.
* D706 and D710 use prior.py as release.dll and oldread.dll and the candidate as FW3Ast.dll and newread.dll, respectively simple.py and ring.py. No extra definitions here or in later runs.
* D711 uses simple.py as FW3Ast.dll and release.dll, ring.py as candidate.dll.
* D712 uses the D707 arrangement with ring.py in place of simple.py. D713 and D716 use the D706 arrangement with mixed.py. D714-715 use D707 with mixed.py. D717 uses D706 with mixed.py. backend.py is a replay entry for mixed.py. The four generated backend files matched the timed R811 sources, and all twelve generated stream headers matched combo and comboall.
