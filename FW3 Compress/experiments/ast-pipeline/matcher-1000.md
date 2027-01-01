# AST 979–1000 — prefix search

Keep the active repeat distances in local values and return both with the
literal tail at each scan boundary. The input, hash table and sequence
store have separate storage. Compute the one-byte backward extension as
a zero or one. Search order and the archive format stay unchanged.

979–986 explored prefetch, stale slot guards, unrolling, adjacent keys,
hash reuse and SIMD. None was a consistent win. 983 and 987–994 changed
search coverage or table geometry. On medium, 983 saved about 4% time
but added 5.24 MB. A larger table in 992 saved 2.87 MB but cost 3.3%
more time. The per-file check in 994 did not justify a new routing rule.

995–998 explored control flow, backward extension and aliasing. Search
alone on the three largest medium files took 404.230 ms in 998 slot 6
against 414.137 and 418.714 ms in the two control slots. 999 tested this
candidate in the encoder. 1000 linked the rebuilt CMake candidate object.

## Desktop Core Ultra 7 265K, integrated encoder, run 1000

Times in ms, medians of four alternating pairs after a warmup pair.
One worker pinned to logical CPU 0 or 20 unpinned workers. Read sorted
.bin files into RAM before timing. Split each 610 MB set into 8 MiB
records and Silesia into 4 MiB records. Includes worker synchronization
and hash checks. Excludes disk I/O, archive metadata and byte comparison.
Negative deltas indicate less time. Wins count faster pairs out of four.

| Input | 1 worker 978 → 1000 | delta | wins | 20 workers 978 → 1000 | delta | wins |
|---|---:|---:|---:|---:|---:|---:|
| Easy | 479.529 → 481.935 | +0.5% | 1 | 38.938 → 38.752 | -0.5% | 2 |
| Medium | 1030.077 → 1010.819 | -1.9% | 4 | 79.309 → 77.612 | -2.1% | 3 |
| Hard | 133.697 → 134.300 | +0.5% | 1 | 26.837 → 26.720 | -0.4% | 2 |
| Random | 94.995 → 95.514 | +0.5% | 1 | 19.333 → 19.338 | 0.0% | 3 |
| Silesia | 350.174 → 350.594 | +0.1% | 2 | 28.651 → 29.304 | +2.3% | 2 |

Medium also improved in 999 by 1.8% and 0.3%. Silesia at 20 workers
regressed in both runs (+3.8% and +2.3%). Revisit that case separately.
Only medium shows a clear single-worker gain. No decoder timing here.

Decoded the reference records and checked against the source. Compared
each timed output with the reference byte for byte after the timer.
All 25 local tests passed. Replay on the largest 11 files of each set
and Silesia reported 330 records, 9131 fast, 4884 compact, 1104 gaps
and zero mismatches. Raw evidence is under Documents/FW3 Data/FW3
Compress/AST Bench/matcher-1000 on the development machine.
