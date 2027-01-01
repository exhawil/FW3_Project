# AST 1036–1046 — Huffman literal output

1036–1037 compared compiler options and FSE state addressing. The added
table preparation did not justify its cost. The sequence writer is unchanged.

1038 failed verification during development. Never use its timings.
1039 separated the absolute output position from the number of pending
bits in each word. 1040–1041 compared two, three and four groups per
iteration. 1042–1043 tested the three-group version on all table sizes.
Medium was faster on one worker but mixed at twenty. 1044 narrowed the
loop to streams with a guaranteed output bound and table log 10 or 11.
The final code emits three groups of five symbols in reverse order and
hands the remaining symbols and residual bits to the original tail.
No changes to the format, decoder, CPU dispatch or checked-buffer path.

## 1045 whole archives

Core Ultra 7 265K, 1,000 files per 610,000,000-byte set, RAM to RAM.
Old and final writer compiled into one executable. One warmup pair and
alternating timed pairs. Medians in ms include the index and metadata.
The harness checked size, logical compressed record digests and full
restored content outside timing on every pass.

| Set | Workers requested | Before | After | Faster pairs | Archive bytes |
|---|---:|---:|---:|---:|---:|
| Medium | 1 | 972.939 | 967.218 | 3/4 | 267257680 |
| Medium | 20 | 74.170 | 73.863 | 6/10 | 267257680 |
| Easy | 20 | 39.995 | 40.526 | 4/10 | 52647496 |
| Hard | 20 | 38.250 | 37.841 | 7/10 | 598918566 |
| Random | 20 | 31.607 | 31.673 | 6/10 | 610072001 |

Do not infer a general multi-worker speedup. Easy regressed 1.3% by
median despite faster isolated literal output. Random changed 0.2%.

## 1046 isolated writer

One worker pinned to CPU 0. Eight variants rotated at each live call,
checking sizes and successful output bytes against the original. The
diagnostic CSV rows have three counters, sixteen table-log byte counts
and eight elapsed sums in ms. Slots 0 and 7 are controls, 1 is final.
Medium, 7,613 calls over 230,086,805 literal bytes, measured 59.125 and
59.015 ms controls vs 52.157 ms final. Easy, 4,236 calls, measured 4.387
and 4.528 ms vs 4.112 ms. These warm times exclude other encoder stages.

25/25 Release tests passed. 37,800 comparisons exercise success, rejected
capacities, guard bytes, end markers and partial groups. Skewed tables
force logs 10 and 11 even with small inputs around group boundaries.
Evidence under Documents/FW3 Data/FW3 Compress/AST Bench/literal-1043.
