# AST histogram screening 1054–1058

NL Desktop, Core Ultra 7 265K, logical CPU 0. Two complete RAM encodes
per 610 MB set, 1,000 files each. The two encodes are the warmup pair
in the archive harness. Both are instrumented. Every intercepted call
rotates eight implementations, with three evaluations per timed visit.
The raw report divides by three. Divide again by two for the per-encode
numbers below. These hot-buffer estimates include timer overhead and
are unsuitable for predicting end-to-end speedups.

The wrapper compares frequency arrays, peak counts and the output guard.
From 1055 it also compares the highest symbol. The archive harness checks
record digests and restores the files after each encode. Slots 0 and 7
contain controls. Each row uses a fixed candidate across all inputs.

| Run, slot | Change | Easy ms | Medium ms | Hard ms |
|---|---|---:|---:|---:|
| 1054, 3 | Reduce only full groups in range and finish scalar | 9.484 | 18.393 | 0.245 |
| 1055, 0 | Original sequence histogram | 9.347 | 18.448 | 0.243 |
| 1055, 4 | Direct output, partial tail, last symbol from mask | 9.309 | 18.320 | 0.244 |
| 1055, 7 | Original sequence histogram | 9.424 | 18.526 | 0.250 |
| 1056, 3 | Eight rows of 16-bit literal counts with bounded reduction | 3.920 | 44.489 | 6.286 |
| 1058, 0 | Original literal histogram | 3.841 | 44.792 | 6.245 |
| 1058, 3 | Padded rows, 16 input bytes per iteration | 3.925 | 44.300 | 6.262 |
| 1058, 7 | Original literal histogram | 3.975 | 44.984 | 6.265 |

1057 duplicated one four-byte read in the reordered variant. The guard
aborted and the result files were empty. Exclude the run. The corrected
1058 passed a local 2,288-call check before desktop replay.

Medium produced 23,130 sequence histogram calls and 7,715 literal
histogram calls per encode. Four rows increased sequence counting time.
Neither splitting the input into independent streams nor varying row
padding delivered a clear win across inputs. Keep both current paths.
Random was omitted from this entropy screen. No baseline was updated.
Local logs and sources are in AST Bench/histogram-1058.
