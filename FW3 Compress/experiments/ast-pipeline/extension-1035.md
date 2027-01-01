# AST 1024–1035 — independent match endpoints

The first four bytes are already known to match. Compute the end from
that fixed point before extending left, then subtract the final start.
The preceding literal count, insertion order, offsets and end of input
are unchanged. This removes the dependency of the forward comparison on
the backward walk. The repeat path can move left by only one byte.

## Screening

1024 traced the 76 large pieces on the medium set. In the second trace,
pieces 72 and 74 started after 62 ms and completed around 73 ms despite
lending 5 and 6 frames. Processing full pieces before tails in 1025 and
delaying the small groups in 1026 changed median time by at most 0.3%
on medium. Neither scheduling change was retained.

1027 compared compiler options. 1028–1031 tested local sequence cursors
and alternative stores. An apparent search gain in 1028 disappeared when
timing whole archives in 1031. 1032 separated the two search directions.
The fourth candidate took 382.405 ms on medium against 399.728 and
405.376 ms in the two controls. These are search-only measurements on
the three largest files, rotating variants on snapshots of the same
tables. 1033 tested this prototype in complete memory archives. Medium
changed from 1006.335 to 973.231 ms at one worker and 76.811 to 74.358
ms at twenty. 1034 simplified the endpoint calculation before integration.

## 1035 final paired comparison

Core Ultra 7 265K, fixed 1,000 files and 610,000,000 bytes per set.
RAM input through final archive including metadata and index. Reference
and rebuilt candidate linked into one executable. One warmup pair per
setting then alternating order. Times are medians in ms. Every archive
was read back and checked for size, compressed record digests and
restored content outside the timer.

| Set | Requested workers | Before | After | Faster pairs | Bytes both |
|---|---:|---:|---:|---:|---:|
| Medium | 1 | 1003.705 | 981.032 | 3/4 | 267257680 |
| Medium | 20 | 75.137 | 74.797 | 3/6 | 267257680 |
| Easy | 20 | 40.940 | 41.232 | 2/6 | 52647496 |
| Hard | 20 | 38.408 | 38.619 | 2/6 | 598918566 |
| Random | 20 | 31.517 | 31.475 | 4/6 | 610072001 |

The repeatable benefit is on single-worker medium. Differences at 20
workers are inconclusive. No disk or decoder timing claims.

25 CTest cases passed. The prefix comparison includes 42 new left
extension cases ending at the input boundary across three table sizes.
The fixture builds overlapping repetitions by period. All 17,331 fast
prefix comparisons passed. Replay on the largest eleven inputs of each
set and Silesia reported 330 records, 9,131 fast, 4,884 compact and
1,104 gap calls with zero mismatches. Raw diagnostics are under
Documents/FW3 Data/FW3 Compress/AST Bench/extension-1035.
