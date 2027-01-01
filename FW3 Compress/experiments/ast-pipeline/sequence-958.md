# AST 958–966 paired sequence restore diagnostics

958 counted Zstd sequences inside verified AST restores. The 610 MB sets were
concatenated in filename order, then divided into 8 MiB records. Silesia used
4 MiB records. Counts describe the internal Zstd stage only.

| Set | Sequences | Matched bytes | Literal bytes | Match ≤ 8 B | Distance 16–31 B | Zero-bit offset |
|---|---:|---:|---:|---:|---:|---:|
| Easy | 15,447,804 | 543,597,736 | 16,970,025 | 21.9% | 1.2% | 11.0% |
| Medium | 31,311,025 | 356,245,630 | 227,752,719 | 62.2% | 5.2% | 35.6% |
| Hard | 302,554 | 5,099,208 | 37,725,473 | 48.4% | 5.9% | 34.0% |
| Silesia | 11,603,927 | 160,085,688 | 45,269,121 | 47.9% | 4.7% | 21.9% |

Random produced no sequence trace. The desktop diagnostics used a 265K,
CPU 0 for one worker and all logical processors for 20. Both paths used
the same records, persistent workers and the 957 HUF object. One warmup
pair and six measured pairs alternated order. Output was checked against
the input after every restore. Time changes below compare the two medians.
Negative values mean faster. These are separate from the frozen lzbench runs.

| Candidate | Medium 1 / 20 | Silesia 1 / 20 |
|---|---|---|
| 959 unified fresh and zero-bit offset selection | +0.6% / +0.7% | +0.9% / +4.2% |
| 960 separate 16–31 B copy loop | −0.3% / −3.6% | −0.1% / +6.7% |
| 961 first 16 B followed by 32 B iterations | +2.1% / +2.8% | +4.6% / −0.6% |
| 962 out-of-line stream tail | +4.9% / +6.2% | +13.0% / +3.9% |
| 963 whole FSE entry loads | −0.1% / −0.3% | +0.1% / −1.4% |
| 964 unconditional literal-length bit extraction | +0.7% / +1.1% | +3.2% / −0.2% |
| 965 Clang 19 -O3 on block decoder only | −1.0% / −0.9% | −2.6% / +3.0% |
| 966 MSVC /Ob3 /Ot /favor:INTEL64 | +0.1% / +0.2% | +0.8% / −0.5% |

No candidate promoted. The desktop CSVs are in AST Bench/sequence-958.
The MSVC x64 diagnostic target ast_sequence_pair requires AST_ENGINE_BENCH,
BUILD_TESTING and the normal non-lab decoder. Pass a folder of .bin files or
one file, optionally followed by the logical CPU index for the single worker.
Set AST_SEQUENCE_REFERENCE to a separately saved ast_decode.c to compare
with a previous implementation. The default reference is the pinned upstream
block source. Both paths link the same optimized HUF implementation.
The checked-in harness additionally fills the destination with the inverse
of the input before each timed run to expose stale output.
