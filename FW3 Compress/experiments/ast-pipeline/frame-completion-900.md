# AST 891–900 — engine screening and frame completion

## Engine

891 profiled the first 11 files of the fixed medium set (600 MB). Running the real planner and reference handling on independent records left 551 of 577 frames on fast_code, 551.53 MB of residual input, 1188.88 ms of 1262.07 ms in the instrumented engine calls. This is a diagnostic pass with interleaved trials, not archive throughput. LZ4 replay on those residuals took 867.35 ms but grew the encoded frames from 252.54 to 334.01 MB.

892–898 screened the first 16 MiB of each of the six largest medium files in a rotating RAM comparison. The 96 MiB subset has limited parallelism. Full restore comparison and digest checks ran outside compression timing. Merging the repcode and ordinary candidate checks cost 14–26% in single-worker compression. Alternate load ordering, compiler flags and aligned-distance heuristics did not show consistent gains. The preliminary 895 wider-table experiment did not explicitly guard a reduced 15-bit table and is excluded from decisions. 896 used exact width dispatch. Its most aggressive 16-bit variant improved single-worker time by 6.8% and 20-worker time by 4.8% but added 1,812,275 bytes. The fastest seven-byte variant (897) saved about 9.7% and 8.3% respectively while adding 2,272,533 bytes. No experimental engine variant was promoted.

## Frame scheduling

Previously each helper broadcast completion to every waiting owner, and each owner locked separately for each of up to eight jobs. Now the owner registers only unfinished jobs under the existing team lock. The last helper in the batch signals only its owner. Workers finish writing their result before acquiring that lock. The batch lives with FrameJobs and is constructed before any handoff. The destructor drains borrowed buffers, including during exception unwinding. Jobs that finish before registration need no notification. No change to compressed bytes or the thread budget.

The concurrent regression exercises four records, early destruction, two rounds of reuse, and an invalid recipe alongside successful work. Existing tests cover scratch-buffer exchange and interleaving synchronous frames.

## Measurements

The targeted contention test uses five owners and fifteen helpers. Each owner submits three fast_code jobs per round for 60 rounds. Jobs use identical synthetic five-bit input per size. Twelve alternating pairs after warmup. The instrumented counts are returns from condition-variable waits, not kernel context switch counts.

| Frame | Old → new median ms | Notifications | Wait returns |
|---|---:|---:|---:|
| 128 KiB | 17.73 → 15.34 | 900 → 300 | 2006 → 300 |
| 1 MiB | 110.69 → 107.90 | 900 → 300 | 3322 → 300 |

Full 20-worker RAM Tree encoding with no notification counters, seven alternating pairs after warmup. Median ms on easy 102.47 → 100.74, medium 203.62 → 205.70, hard 77.36 → 77.14. Median paired savings were −0.79%, −0.19% and +0.28%. No general throughput improvement established. No single-worker change is expected because helpers are disabled on that path.

All 25 clean build tests and 20 additional frame job test repetitions passed. Release CLI verified all 4000 files by SHA-256 and modification time, with unchanged archive sizes across all four sets. Cross-decoding against 890, recovery, corrupt reference rejection and target preservation passed. Raw results are under AST Bench/frame-completion-900.
