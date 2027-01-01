# AST 901–908 — paired search lookahead reuse

The fixed step probes the positions p and p+1 and hashes q and q+1 for the next pair. After a repeat-offset match or a first-position match, q is p+2. A second-position match increments p so q+1 is the insertion position instead. The implementation retains the corresponding index before backward extension. When the step is wider it computes the index directly. The loop requires 12 readable bytes, leaving at least nine at the fallback load after the second-position advance. A chained repeat with no intervening literals now writes just its sequence.

## Rejected candidates

901–905 used scratch tables for ordinary large fast_code frames. Storing a full four-byte prefix with an index doubled the table footprint. A 20-bit position and 12-bit fingerprint fit into four bytes. The diagnostic 903 run on medium counted 114,064,212 first and 102,454,589 second comparison opportunities, with 12,106,875 and 7,868,274 passing the respective tag checks. These are logical candidate counts, not retired loads or cache misses. The remaining 19,975,149 comparisons are 9.23% of the original opportunities. Despite this, the 96 MiB screen was slower with packed tags. Neither scratch storage nor tag checks are in the retained implementation. 906 tried using the upper four bytes of a wider load to determine match length and did not give a consistent improvement.

## Measurement

907 screened six variants on the first 16 MiB of six medium files. 908 compared the retained variant against 900 in the same executable on the complete 610 MB medium set, 1000 files. RAM Tree encoding includes metadata. Input loading and restore checks are outside timing. One warmup pair and five alternating measured pairs per worker count. All compressed record digests matched across both modes and worker counts. Output was 267,257,529 bytes.

| Workers | Old median ms | New median ms | Median paired saving | Wins |
|---|---:|---:|---:|---:|
| 1 | 1401.660 | 1390.330 | 1.46% | 4/5 |
| 20 | 192.341 | 190.713 | 0.73% | 5/5 |

The median paired saving is computed from each pair separately. The difference between the two time medians is 0.81% and 0.85% respectively. This is a small observed change on one workload. No decoder change.

## Verification

All 25 tests passed. The prefix test compared 17,289 blocks, including isolated first, second and repeat-offset matches ending eight bytes before the frame boundary for all three hash widths. Differential replay across the first 11 files from each set covered 304 records, 8,418 fast blocks, 3,859 compact blocks and 1,104 gap updates with zero mismatches. Release CLI round trips matched SHA-256 and timestamps on 4000 files. Seven cases cross-decoded with 900. Corrupt input rejection, interruption and recovery passed.

Raw results are under AST Bench/prefix-reuse-908.
