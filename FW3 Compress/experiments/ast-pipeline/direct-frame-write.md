# AST 843 — final-buffer encoding and stored frame publication

For a single lane with immutable resident input and fixed memory output,
the scheduler already knows the next archive offset. Encode independent
pieces there when a full scratch span fits. Tight buffers keep the old
scratch path. The caller owns the entire capacity and may only consume
the returned archive length. Output must remain disjoint from input.

With multiple lanes the writer reserves a range only after the encoded
length is known. For borrowed Store payloads, the engine records the
content digest and a pending header. After reservation it finishes the
frame tag and copy together using the existing AVX2 streaming routine,
with a portable fallback. The scheduler validates the reservation and
the prefix and payload bounds. The existing borrowed-view gate remains
in place. The archive is publishable only after all workers finish.

## Screening

Applying borrowed views unconditionally slowed single-thread hard and
random in all six pairs. Trial 841 instead wrote directly from one lane
and won all four single-thread pairs in each set. Trial 842, deferring
the Store tag until the final memory copy, won 8/10 hard and 10/10 random
pairs at 20 requested threads. The combined implementation is 843.

## Final comparison

Same PC, separate 839 and 843 Release memory benchmarks, process order
839, 843, 843, 839. Each process warms up both its serial control and
resident path. Medians below use resident measurements only. There are
eight timed measurements per build and cell, except four for easy and
medium at one thread. Each fixed set is 610,000,000 bytes and 1,000 files.
Reads, initial output allocation and verification are outside timing.
The thread count is requested, with adaptive worker startup. These are
RAM-to-RAM results. The ordinary CLI file writer does not use these paths.

| Set | One thread ms | Time saved | 20 threads ms | Time saved | Bytes both |
|---|---:|---:|---:|---:|---:|
| Easy | 648.023 → 640.000 | 1.24% | 89.757 → 90.473 | -0.80% | 52647496 |
| Medium | 1361.010 → 1326.695 | 2.52% | 183.921 → 184.617 | -0.38% | 269044527 |
| Hard | 203.542 → 181.435 | 10.86% | 82.150 → 77.206 | 6.02% | 598983895 |
| Random | 134.507 → 95.974 | 28.65% | 61.169 → 52.287 | 14.52% | 610072001 |

The clearest benefit is on stored data. Some highly compressible inputs
saw small increases at 20 threads. Archive sizes matched across versions.
Each process compared logical payload digests with its serial path and
restored all bytes after every encode. Different physical commit order
between workers is allowed.

## Verification

25/25 CTest cases, including exact and one-byte-short output, guard bytes,
and byte-for-byte Store frames at threshold boundaries. Scalar and AVX2
AddressSanitizer runs passed the memory regression. Release interruption,
recovery and corruption tests passed. 839 CLI restored all 4,000 files
produced by 843 with matching hashes and timestamps. Raw measurements
and commands are in AST Bench/direct-frame-write-843.
