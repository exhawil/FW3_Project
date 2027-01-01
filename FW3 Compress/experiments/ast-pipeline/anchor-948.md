# AST 944–948 · Reference anchor search

944 screened SSE2 and AVX2 window sizes. 945 added runtime feature checks and isolated calls. 946 compared unrolling factors. 947 builds the AVX2 scan in its own x86-64 compilation unit. The engine and reference splitter share a CPU and OS feature check. Dispatch is cached, keeping the existing SSE2 and scalar paths on other hosts. Each iteration checks two successive 32-byte spans in order. A final short span goes to bounded memchr. The first hit, dictionary updates, matching criteria and format are unchanged.

## 948 split probe

Each 200,000,000-byte first file was split in 8 MiB windows and 1 MiB frames. The probe applies the splitter even when the full planner would choose a different transformation. Savings subtract nine bytes per command and two per nonempty command list, before downstream coding. Command and literal digests, counts and savings agreed. Times are paired medians in ms over ten alternating pairs per CPU. CPU 4 was measured twice after substantial variability on easy.

| Set | Commands | Bytes saved | CPU 4 first | CPU 4 repeat | CPU 16 |
|---|---:|---:|---:|---:|---:|
| Easy | 1539 | 25,917,278 | 27.05 → 28.79 | 16.75 → 15.96 | 21.56 → 21.84 |
| Medium | 18,205 | 15,760,036 | 22.87 → 22.44 | 25.21 → 23.23 | 31.12 → 30.06 |
| Hard | 336 | 1,535,235 | 18.59 → 17.15 | 18.66 → 17.47 | 24.32 → 22.83 |
| Random | 0 | 0 | 14.10 → 12.99 | 14.89 → 13.55 | 18.96 → 17.14 |

## RAM archive compression

Same executable, changing only the scanner. Four alternating pairs after warmup. One worker uses six 16 MiB prefixes and 20 workers use the full 610 MB set. Input loading and verification are outside the encode timer. Compressed record digests agreed and every archive restored byte-for-byte.

| Set | One worker ms | 20 workers ms | Faster pairs at 20 |
|---|---:|---:|---:|
| Easy | 98.60 → 104.90 | 111.67 → 106.95 | 4/4 |
| Medium | 218.04 → 218.06 | 210.95 → 203.41 | 4/4 |
| Hard | 26.71 → 26.51 | 78.29 → 78.45 | 2/4 |
| Random | 13.89 → 13.15 | 51.99 → 50.31 | 4/4 |

A follow-up pinned easy to CPU 4 and measured 104.24 → 102.53 ms over twelve pairs, eight faster. Hard at 20 workers measured 75.80 → 75.89 over ten additional pairs, five faster. No consistent whole-archive improvement on hard or single-worker easy.

The vector boundary test covers lengths 0–1024 with three anchor values, absent anchors, final-byte hits and earlier hits. Both scalar and vector test targets passed. All 25 tests passed, along with seven cross-version CLI cases against 943, corruption and recovery checks, and SHA-256 and timestamp comparisons for all 4000 files. Archive sizes stayed unchanged. Raw data under AST Bench/anchor-948.
