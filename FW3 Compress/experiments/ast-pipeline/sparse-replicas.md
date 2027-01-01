# AST 839 — partial classification of wide replica runs

836 used a single majority vote when two full directory rows exceeded
the cache. 839 retains individual votes and reads additional pairs
within the remaining 8 MiB and 512-position limits. Adjacent columns are
spread across the run, and source folders rotate. The initial probes
avoid repeatedly sampling the same residue modulo two or three. For
wide runs the planner uses all three initial pairs when available.

Unobserved columns retain the majority decision unless there is dense
evidence (at least 16 observations, no gap over 1/8 of the run) for a
single transition with at least six observations on each side, or a
period of 2–8 matching all observations with four or more occurrences
per phase. Only layout is predicted. The encoder still checks every
copy. No new wire commands or decoder dependencies.

## Resident experiment

Toggle the 836 and 839 planners in one executable. Eight folders of
96 leaves, 64 KiB each, with random-set seed fragments. Shared leaves
have the same contents across folders. Local leaves use a folder-specific
seed with byte 480 set to the leaf index. 12 alternating warm pairs,
medians in ms. Restore timing includes byte verification.

| Generated arrangement | Encode 1 | Encode 20 | Restore 20 | Archive bytes |
|---|---:|---:|---:|---:|
| Even shared | 8.360 → 6.098 | 6.065 → 4.574 | 5.651 → 4.151 | 19960735 → 4237041 |
| Odd shared | 10.021 → 6.172 | 7.323 → 4.825 | 6.832 → 4.723 | 27313244 → 4237043 |
| First half shared | 9.355 → 6.185 | 7.342 → 5.016 | 6.962 → 4.910 | 26265004 → 4237017 |
| Every third shared | 8.401 → 6.006 | 6.293 → 4.587 | 5.481 → 4.018 | 18927324 → 3914604 |
| Irregular split | 8.564 → 7.500 | 6.657 → 5.921 | 5.780 → 5.161 | 19960735 → 12623066 |
| Parity inverted at 41–50 | 8.661 → 8.610 | 6.043 → 5.850 | 5.351 → 5.256 | 19960735 → 19960735 |
| Even shared, others unrelated | 10.539 → 9.797 | 8.114 → 7.928 | 7.461 → 7.825 | 28346655 → 28346561 |

The inverted region fooled the initial probes into unanimity. Partial
classification cannot help if the initial decision never requests it.
Unrelated leaves may increase decode time without useful size savings.

## Release CLI 836 → 839

For the even-shared case the first two folders contain 12 MiB. With
20 requested threads and nine alternating pairs after cross-version
warmup, median encode was 39.927 → 39.765 ms, restore 115.786 → 110.988 ms,
archive size 19960867 → 4237378 bytes. Restore times had substantial
outliers, including 524 ms. No general disk speedup inferred.

The four fixed single-folder sets bypass this path. Five warm pairs,
CLI encode medians in ms, easy to random, were 164.99 → 167.98,
255.66 → 256.35, 233.26 → 230.82 and 228.14 → 228.94. Metadata and
encoded record fingerprints matched. 836 restored all 4,000 files with
matching SHA-256 and timestamps.

All 25 CTest cases passed, including 105 combinations of file size,
folder width and count checking cache budgets, unique reads, bijective
layout and source identity. The Release suite passed full and selected
wide restore, corruption and interruption checks. Raw measurements and
test harnesses are under AST Bench/sparse-replicas-839.
