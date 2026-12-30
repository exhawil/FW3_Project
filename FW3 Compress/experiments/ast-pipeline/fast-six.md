# AST 569 fast-code lookup

The normal fast_code profile now uses six-byte keys and a 15-bit hash log.
The table grows from 64 to 128 KiB at full size. Pairs use adjacent keys
from one eight-byte read. The five-byte gap shortcut falls back to upstream
for six-byte keys. AST_MATCH_LAB retains its historical 5/14 controls.
Preprocessing, file scheduling, archive framing and decoder are unchanged.

## Diagnostics

Control 521 represents 519. On the first 16 MiB from each of six medium
files, 6/14 reduced encode time by 8.83% but added 2.379% bytes. With
6/16 it took 5.92% longer and saved 0.885%. We selected 565 (6/15).
Rejected temporary 16-bit table prototypes after an access violation
with shared storage and inconsistent sizes with separate storage.

In trace567, five alternating pairs after warmup on all 610 MB of medium
data gave a median paired single-worker time reduction of 4.14%.
Serial restore medians were 552.05 and 530.17 ms. At 20 workers encode
medians were 170.51 and 173.36 ms, so no clear win there. Easy and hard
single-worker encode changes were within 0.6%. Six supplementary inputs
(trace568, three pairs, 8 MiB blocks, some overlap) showed 0.15 to 1.66%
lower median paired encode time. Every pair included a byte comparison.

## Fixed lzbench results

Core i7-12700H, memory only, one pass per setting. Four sets of 610 MB,
1000 files each, joined within set, 8 MiB chunks. Sum raw bytes divided
by sum of times. Silesia uses 4 MiB chunks and is separate.

| Workers | Encode MB/s 519 → 569 | Decode MB/s 519 → 569 |
| --- | --- | --- |
| 1 | 1003.03 → 1021.05 | 2467.41 → 2513.86 |
| 20 | 6141.58 → 6207.83 | 10237.75 → 10195.57 |

Output grew from 1,529,827,951 to 1,530,721,601 bytes (+0.0584%).
All five inputs had equal compressed lengths across worker counts.
Random data with unchanged output varied by −11.54% in 20-worker encode
throughput. Treat small one-pass gains as observations only.

Release passed 22 tests. AddressSanitizer covered 5632 paired blocks.
Replay found zero mismatches against pinned Zstd with matching settings
across the four sets and Silesia. CLI 519 and 569 tested and extracted
each other's archives with matching paths and SHA-256 across 218 entries.
