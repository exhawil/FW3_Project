# AST 909–913 — vector length and distance coding

The AVX2 path now processes 16 sequences per iteration. It keeps literal and match lengths in adjacent unsigned 16-bit lanes and computes both sets of ramps with shared shifts, additions and minima. The exponent term remains separate for each length. A zero exponent gives a large unsigned value after bias subtraction, so the identity ramp wins. The distance calculation skips the per-lane shift only if all eight values fit within 24 bits. It still handles the full unsigned input range. The two 128-bit lanes are interleaved at the final stores. A partial final batch reads the last 16 whole sequences again, with the original scalar loop for fewer than 16 sequences. The caller's CPU dispatch threshold, long-length correction and wire format are unchanged.

## Rejected candidates and regression coverage

910 exposed a short-length shortcut that passed the original synthetic profiles but mapped match base 118 to 43 instead of 42. 911 tested clamping the last plateaus. This shortcut was dropped. Another candidate specialized lengths below 16 and 32. Only 42.5% of the medium eight-command groups and 24.5% of easy groups qualified, and the added branch made both slower. 912 combined lane-local packing and final permutations.

The permanent test now adds all 8192 pairs with literal length 0–63 and match base 0–127. The short batches cover every remainder modulo 16, with and without a long length at the start of the final vector. All 288 batches matched the pinned reference, including the original full-range and wide-offset tests.

## Real inputs

913 captured the actual code arrays during RAM archive creation. For each call it rotated the two implementations in ABBA or BAAB order with three conversions per visit. Every code array was compared. The times below are aggregate elapsed milliseconds normalized to one conversion per call, including timer overhead on hot data. The host showed substantial timing variation between runs. Compare within rows only.

| Set | Sequences | Previous ms | New ms | Time saved |
|---|---:|---:|---:|---:|
| Easy | 15,468,329 | 63.173 | 37.031 | 41.4% |
| Medium | 31,260,832 | 55.648 | 33.099 | 40.5% |
| Hard | 316,605 | 0.953 | 0.540 | 43.4% |

Random had only one call with 1112 sequences, too little for a speed estimate.

## Same-core follow-up and whole archives

The unpinned single-worker medium control varied from 2766 to 4897 ms over four trials. A follow-up confined the benchmark process to logical CPU 4. The paired conversion cost remained lower on medium (19.937 → 11.862 ms) and easy (9.749 → 6.300 ms). In a separate uninstrumented run using the first 16 MiB of each of the six largest files, eight pairs showed median paired savings of 0.54% on medium and 0.42% on easy.

Below are medians of four alternating pairs after warmup across each complete 610 MB set. Tree::encode includes metadata and excludes loading and verification. The single-worker columns use the same-core follow-up. The 20-worker columns use normal Windows scheduling. The hard set only had an unpinned comparison.

| Set | One worker ms | 20 workers ms |
|---|---:|---:|
| Easy | 648.938 → 649.177 | 185.424 → 184.050 |
| Medium | 1354.725 → 1358.005 | 436.501 → 437.586 |
| Hard | — | 109.641 → 106.293 |

Same-core median paired thread cycle counts dropped 0.47% on easy and 0.30% on medium. No consistent end-to-end elapsed time improvement was established. These timings include much more than the code conversion itself.

Every compared archive restored byte-for-byte, and compressed record digests agreed between modes. All 25 tests passed. Release CLI cross-decoded seven cases against 908. Corruption and interruption tests passed. All 4000 fixed files matched SHA-256 and timestamps, with unchanged archive sizes. Raw measurements are under AST Bench/vector-codes-913.
