# AST 833 — scheduling repeated directory layouts

The encoder checks equal-size runs in the existing stable size order.
When consecutive folders have the same sequence of leaf names and each
folder fills at least one history window, transpose those runs to put the
same leaf names together. Source IDs and metadata are permuted together.
Directory records precede files when reordered. Listing order can change.
The decoder still uses its ordinary stable size sort, independent 24-file
windows, and existing byte-verified references. No extra file content reads.

## Resident controlled test (832)

Eight directories × 96 files. Each leaf repeats a 10,000-byte fragment of
one of 96 inputs from the indicated fixed set. Alternate index off/on for
12 pairs after warmup. Restore timing includes byte comparison and excludes
index parsing. The 833 change only affects Windows directory enumeration.

| Input | Encode 1 ms | Encode 20 ms | Restore 20 ms | Archive bytes |
|---|---:|---:|---:|---:|
| Easy | 14.711 → 2.504 | 3.496 → 2.002 | 1.769 → 1.217 | 1326212 → 188764 |
| Medium | 21.220 → 3.269 | 4.239 → 2.185 | 2.227 → 1.303 | 3982404 → 519473 |
| Hard | 4.225 → 1.190 | 2.265 → 1.702 | 1.376 → 1.091 | 7693060 → 983316 |
| Random | 2.211 → 0.974 | 1.642 → 1.310 | 1.318 → 1.077 | 7722876 → 987043 |
| One-byte edits | 2.162 → 0.973 | 1.737 → 1.216 | 1.296 → 1.042 | 7722876 → 1017283 |
| Same names, unrelated data | 2.236 → 2.267 | 1.621 → 1.745 | 1.289 → 1.300 | 7722876 → 7723171 |

## Release CLI 830 → 833

20 threads requested, medians of five alternating warm pairs. 768 actual
files in eight directories with one byte changed per revision for half of
the names. 10 KB uses medium small file fragments, 64 KiB uses consecutive
slices of the first large medium file. SHA-256 and timestamps verified.

| Bytes per file | Encode ms | Archive bytes | Extract ms |
|---|---:|---:|---:|
| 10000 | 36.920 → 40.632 | 3983565 → 534835 | 111.532 → 108.055 |
| 65536 | 49.319 → 39.610 | 24981079 → 3207103 | 119.876 → 125.313 |

For 10 KB each archive was read by the other version to test interoperability.
For 64 KiB each version read its own output. Restore timings were variable,
including two 833 runs over 230 ms at 64 KiB. No general disk speedup claimed.

Fixed 610 MB controls with identical logical payloads and archive sizes,
20-thread CLI encode medians in ms, easy to random, were 160.42 → 163.72,
253.53 → 255.58, 231.50 → 233.12 and 229.03 → 227.14. Each has a single
input directory and bypasses regrouping. 830 extracted all 4,000 files
from 833 archives with matching hashes and timestamps.

## Directory timestamps and regression checks

On Windows, freshly populated subdirectories sometimes returned an older
last-write time through the parent listing than through a direct lookup.
832 reproduced directory-only time differences in 12/16 fresh tests.
833 reads attributes once per subdirectory before enumeration and checks
its type again. All 16 retries matched. The CLI tests cover exact and
edited copies, selection, corruption and forced interruption. 25/25 CTest
cases passed including metadata permutations across two distinct size runs.
Raw data and harness files are in AST Bench/replica-groups-833.
