# AST 881–887 — shifted binary repeats

## Diagnostic

881 processed the first 11 files from each fixed set, using the ordinary encoder on each independent 8 MiB record. It parsed the emitted references, then searched the remaining bytes within that record with one latest position per 24-bit hash, updated at each byte with a complete 16-byte key available. It required exact non-overlapping matches of at least 160 bytes in prior frames or 1024 bytes within a frame. This is a greedy lower-bound search for opportunities outside reference commands, not an estimate of compressed bytes saved. The backend may already encode the same patterns.

| Set | Additional local bytes | Additional prior-frame bytes | Of both, distance not divisible by 1024 |
|---|---:|---:|---:|
| Easy | 27,730,278 | 14,148,659 | 40,836,217 |
| Medium | 4,471,108 | 22,789,365 | 26,709,438 |
| Hard | 318,129 | 896,970 | 1,169,266 |
| Random | 0 | 0 | 0 |

882 tried eight landmarks over the large easy and medium files. Using 0x20 everywhere moved medium payloads from 264,056,537 to 259,524,472 bytes but increased easy payloads by 185,492 bytes and increased text scanning time. 883 compared a wider byte selection on every third record. 884 and 885 tested recipe routing and probe intervals on every other record. Shorter steps consumed more time. The retained policy keeps the original 160-byte interval.

## Integration

887 uses the existing 256-byte sample only on the final binary classification path. At least eight zero bytes and less than 40% printable ASCII select 0x20. Other decisions keep 0x5d. The first ordinary plan of an independent multi-frame record sets the landmark for the dictionary. Resetting history restores the default. The engine, scheduler, copy validation and archive format are unchanged. A scalar and SIMD regression case uses a 600-byte copy shifted by 127 bytes, checks reconstruction, and checks reset.

## Validation

A stale incremental Ninja build left the callers of the changed Plan structure unrecompiled. Both preprocessing tests crashed. A new build directory compiled all callers and all 25 tests passed. The RAM harness compares compressed digests across thread counts and repetitions within each mode. Different modes may generate different streams. Every restore is compared with the original bytes.

886 used a 50% text cutoff and saved 2,958,509 bytes on medium but added 19,616 on easy. 887 tightened the cutoff to avoid that regression. Five alternating pairs after warmup per set, in-memory Tree encoding, medians in milliseconds. Restore includes comparison with the original contents inside the output callback. Timings compare the route enabled and disabled in one binary, so shared planner costs are present in both. No consistent speedup.

| Set | Bytes saved | Encode 1 | Encode 20 | Restore 1 | Restore 20 |
|---|---:|---:|---:|---:|---:|
| Easy | 0 | 639.42 → 645.67 | 91.93 → 92.34 | 247.13 → 245.61 | 82.64 → 83.01 |
| Medium | 1786847 | 1332.81 → 1345.14 | 176.65 → 176.13 | 544.72 → 542.00 | 97.55 → 100.62 |
| Hard | 65329 | 176.01 → 178.99 | 73.75 → 74.34 | 116.56 → 114.63 | 63.18 → 64.74 |
| Random | 0 | 93.65 → 93.83 | 48.21 → 47.85 | 81.33 → 81.60 | 43.95 → 43.77 |

Release CLI 887 restored all 4000 fixed files with identical SHA-256 and timestamps. Sizes were 52649374, 267259680, 598920449 and 610073755 bytes. Seven synthetic inputs and seven separate installed development binaries were cross-decoded in both directions against 880. Shifted binary input went from 22970143 to 22884781 bytes. Three CMake executables saved 13528 bytes combined. Two compiler DLLs and two static libraries were unchanged. Corruption, conflict and interruption tests passed.

Logs and measurement sources are under AST Bench/binary-anchors-887. Keep the build separate from the installed release until speed and generalization improve.
