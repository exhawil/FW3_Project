# AST 834 — validating directory similarity before reordering

The stable size and repeated-name planner now asks for content evidence
before changing a run. Compare up to three pairs from different columns
and generations, stopping when the majority is decided. Each pair votes
for grouping when at least five of seven interior 16-byte ranges match.
This is a scheduling estimate only. Exact copies and delta commands
still require byte verification in the encoder.

Each sampled position is read once. Retain an immutable view for memory
input or the complete sampled file for a filesystem source. Remap those
positions on acceptance and keep them unchanged on rejection. The worker
loads the cached bytes into its normal history window. The cap is 32 files
and 8 MiB per operation. Exhaustion leaves subsequent runs in their
original order. No archive format or decoder change.

## Measurements

Same-PC Release 833 → 834, 20 requested threads. The adversarial set has
24 folders of 32 matching leaf names each. In each folder, take 10,000
bytes from a different random-set file and vary byte 480 by leaf.
Across folders, the same leaf names have unrelated contents. Alternating
order after warmup, median of nine pairs, same encoder and decoder build
within each timed round trip. Verify hashes and timestamps after timing.

| Metric | 833 | 834 |
|---|---:|---:|
| CLI encode ms | 42.991 | 35.539 |
| CLI restore ms | 114.074 | 109.522 |
| Archive bytes | 7723221 | 538825 |

Both operations won 7/9 pairs, with substantial disk timing outliers.
In a separate five-pair cross-version test on this layout the 834 output
took longer to extract with 833 (129.850 vs 110.511 ms). Do not infer a
general decoder speedup. The 8 × 96 genuine replica control with half
the files edited retained identical size (534839 bytes), with CLI encode
36.541 → 37.432 ms. Both directions restored correctly.

Resident tree encode including metadata, toggle content gate in the
same executable, 12 alternating pairs, verify restored bytes separately.
The local cases vary within folders as described above. Common padding
adds 512 zero bytes at each end in place. The mixed case alternates
between within-folder and cross-folder similarity.

| Generated set | 1 thread ms | 20 requested ms | Bytes |
|---|---:|---:|---:|
| Local 24 folders | 2.069 → 0.841 | 2.154 → 1.511 | 7723522 → 538132 |
| Local 8 folders | 1.083 → 0.773 | 1.577 → 1.454 | 2613923 → 378332 |
| Common padding | 3.886 → 1.184 | 2.068 → 1.694 | 2352291 → 315388 |
| Mixed | 1.271 → 1.280 | 1.514 → 1.669 | 3077795 → 3077795 |
| Unrelated | 2.197 → 2.210 | 1.786 → 1.607 | 7723171 → 7722876 |
| Identical medium | 3.415 → 3.386 | 2.123 → 2.089 | 519473 → 519473 |

The all-or-nothing vote can miss mixed layouts. Fixed single-directory
610 MB CLI sets bypass this decision. Five-pair encode medians in ms
were 162.01 → 162.58, 263.55 → 267.15, 235.15 → 231.52 and 229.27 →
229.34. Logical payloads unchanged. 833 restored all 4,000 files with
matching SHA-256 and timestamps.

CTest 25/25. The memory regression checks each source callback exactly
once for accepted, rejected and misleading samples at 1 and 16 threads.
An initial interruption run failed a combined cleanup assertion. The old
test walked the entire fixture after detecting a temporary file. The
test now stops at the child's first matching temporary file and reports
leftovers separately. Four successive full Release runs passed with the
new local-copy regression. The first failure's exact cause is unconfirmed.
Raw timings and drivers are under AST Bench/replica-sampling-834.
