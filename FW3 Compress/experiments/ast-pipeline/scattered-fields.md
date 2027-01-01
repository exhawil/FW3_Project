# AST 830 — matching interleaved revisions

The decoder reconstructs size order and history boundaries from metadata.
Keep that layout and the original read order. Each encoder records up to
24 offsets, sizes and pairs of four-byte samples, 384 bytes of entries.
No new file reads. A zero history resets the worker. After the usual
exact, adjacent and delta checks miss, try at most two older samples
with matching prefix and suffix keys. For a truncated prefix, test the
final 16 bytes at the candidate length, then verify the whole prefix.
Sample equality alone never authorizes a copy. Existing tags 128 and 129
still refer only to the current worker's decoded history.

## Resident archive experiment

Toggle the extra index in one executable, alternate order for 12 pairs
after warmup, check every restored byte outside encoding time. 768 files,
four source families interleaved per group of 24. Start with the first
10,000 bytes of small fixed-set files. Remove 10 × global index bytes at
offset 480. The header case fills both ends with 128 zeros. The two-edit
case changes bytes 480 and length minus 420. Medians in milliseconds.

| Generated set | One thread off → on | 20 requested off → on | Archive bytes off → on |
|---|---:|---:|---:|
| Easy | 7.295 → 2.329 | 2.646 → 2.015 | 617819 → 201453 |
| Medium | 6.009 → 2.915 | 2.439 → 2.052 | 694202 → 457356 |
| Hard | 1.619 → 0.980 | 1.667 → 1.571 | 929903 → 857058 |
| Random | 1.312 → 0.808 | 1.401 → 1.345 | 907617 → 858164 |
| Common header | 2.298 → 1.547 | 1.562 → 1.493 | 887661 → 831554 |
| Two edits | 1.364 → 0.783 | 1.259 → 1.133 | 977797 → 865202 |
| Three edits | 1.419 → 1.474 | 1.254 → 1.282 | 1085578 → 1085578 |

No benefit across group boundaries. A third edit or mismatched samples
can leave the search cost without a usable reference.

## Controls

First two timing columns use the original 989 small files of each fixed
set, 30 alternating RAM pairs, identical output sizes. Last column uses
the full 1,000 files (610 MB) per set with Release CLI 828 and 830,
five warm alternating pairs. CLI metadata and record fingerprints match
after removing physical write order. All times are median ms.

| Set | RAM 1 off → on | RAM 20 off → on | CLI 20 828 → 830 |
|---|---:|---:|---:|
| Easy | 17.018 → 17.064 | 3.831 → 3.832 | 164.90 → 166.07 |
| Medium | 25.227 → 25.278 | 4.964 → 4.902 | 256.42 → 257.18 |
| Hard | 4.034 → 4.018 | 1.975 → 1.930 | 229.89 → 231.19 |
| Random | 2.917 → 2.941 | 1.770 → 1.793 | 228.30 → 230.17 |

CLI medians increased by 0.30–0.82%. The isolated 20-thread RAM times
moved in both directions. No general speed gain established.

828 extracted all four 830 archives with matching SHA-256 and timestamps.
A separate seeded 768-file interleaved set passed both directions
(1376095 → 1335016 bytes). CTest 25/25, Release interruption suite and
selection of record 24 referencing record 1 passed. Measurements and
harness files are in AST Bench/scattered-fields-830.
