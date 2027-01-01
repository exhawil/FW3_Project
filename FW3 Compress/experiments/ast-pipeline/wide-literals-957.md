# AST 954–957 — four-stream variable-width literal decoding

954 linked the pinned Zstd x64 assembly with Clang-compiled HUF code. Six of seven
20-worker synthetic patterns took longer than the existing MSVC path. Rejected.
955 interleaved four independent 12-bit lookup chains. 956 moved the fourth chain
between reloads for the other three. 957 integrates the latter in the MSVC x64
decoder only. Fixed alphabets still use the earlier specialization.

The fast loop uses the low-bit marker technique from Zstd's HUF decoder.
Four lookups consume at most 48 bits after at most eight initial bits. Every
lane reserves seven readable bytes before its pointer and eight writable
bytes before its segment end for each iteration. The tail restores unmodified
input words and uses the existing stream completion and corruption checks.
No encoder or format change.

## Core Ultra 7 265K

Paired literal_decode_bench diagnostic with the original 948 HUF object
rebuilt under the reference prefix, identical block decoder and frames,
one warmup pair then eight alternating pairs. Median time in ms. The three
alphabets below reached the new branch in a separate instrumented probe.

| Alphabet | 1 worker before / after | 20 workers before / after |
|---|---:|---:|
| 48 | 14.575 / 14.062 | 1.587 / 1.492 |
| 80 | 20.958 / 19.945 | 1.929 / 1.760 |
| 95 | 24.017 / 22.898 | 2.352 / 2.129 |

Single-pass lzbench restore against the saved desktop 948 run in MB/s.
Only the specialized HUF object was replaced. The raw CSV codec label still
reads FW3 AST 948. All ten compressed sizes matched. The last column comes
from a separate untimed, byte-verified probe with filename-sorted input and
8 MiB chunks (4 MiB for Silesia). It counts literal bytes in eligible blocks,
including their scalar tails. Its file grouping differs from lzbench.

| Input | 1 worker before / after | 20 workers before / after | Eligible bytes |
|---|---:|---:|---:|
| Easy | 3462 / 3540 | 27973 / 28858 | 1,206,553 |
| Medium | 1568 / 1564 | 17864 / 18258 | 27,546,735 |
| Hard | 7855 / 8194 | 26111 / 24084 | 170,407 |
| Random | 9092 / 9715 | 29847 / 28883 | 0 |
| Four sets | 3437 / 3487 | 24460 / 24159 | 28,923,695 |
| Silesia | 2135 / 2070 | 20554 / 21334 | 3,549,525 |

No demonstrated overall throughput win. Even the random control varied by
several percent. Profile higher-coverage sequence and history reconstruction
before further tuning this loop. The 25 Release CTest cases passed including
six added alphabet sizes in the differential and corrupted-frame tests.
Raw measurements are under AST Bench/huf-954 and AST Bench/huf-957.
