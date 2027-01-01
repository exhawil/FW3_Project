# AST 930–934 — stored-frame verification

The large stored record reader already hands immutable slices to the sink. It previously scanned each payload to check the frame tag and then scanned it again to check the frame and record digests. 933 interleaves the independent seeded tag and regular stripe accumulators on AVX2. Both digest domains still use their own end-of-frame rules. The shared finalizer handles exact multiples of 1024 and regular internal stripes. The caller checks frame bounds before reading, checks each tag and frame digest, and compares the final record digest before publishing any slices. Single frames, short last frames and CPUs without AVX2 retain the existing validation path.

930–931 found that simply interleaving the operations slowed down logical CPU 4. 932 added bounded cache hints at distances of 1–3 KiB. The 2 KiB version performed well on both core classes. 934 compared the final implementation with the previous two scans in the same executable. The 96 MiB probe uses twelve eight-frame records from the fixed random set, with twelve pairs after warmup. The core CSV ms column is millions of thread cycles and restore is elapsed milliseconds.

| CPU | Previous ms | New ms | Faster pairs | Million cycles |
|---|---:|---:|---:|---:|
| 4 | 7.00 | 5.03 | 12/12 | 18.48 → 13.45 |
| 16 | 12.89 | 10.98 | 10/12 | 32.99 → 28.30 |

## Archive restore

One immutable RAM archive per comparison. The restore clock includes sink byte comparisons, excludes initial loading, encoding and metadata parsing. The single worker uses six 16 MiB prefixes. The 20-worker run uses all 1000 files and 610 MB. Eight alternating pairs after warmup, plus a separate sixteen-pair follow-up for both full sets. Table shows pooled medians, with mode 0 as control and mode 1 as the new verifier.

| Set | Workers | Previous ms | New ms | Faster pairs |
|---|---:|---:|---:|---:|
| Random | 1 | 15.53 | 15.20 | 5/8 |
| Hard | 1 | 23.47 | 23.43 | 5/8 |
| Random | 20 | 51.26 | 49.50 | 18/24 |
| Hard | 20 | 76.78 | 78.15 | 11/24 |

Hard medians went from 73.92 to 79.51 ms in the first eight pairs and 77.13 to 78.15 in the follow-up. No reliable improvement on that workload. Random medians went from 50.50 to 48.95 and 53.38 to 49.50 respectively. These are RAM results on one host.

The frame tag test now checks 17 tail lengths including 1023/1024/1025, unaligned ends, payload and tag corruption, wrong record digests, and a wrong frame digest with a recomputed tag. All 25 tests passed. Release CLI cross-decoded seven cases with 927, passed corruption and recovery checks, and matched all 4000 SHA-256 hashes and timestamps. Archive sizes unchanged. Raw data under AST Bench/stored-934.
