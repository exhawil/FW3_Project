# 1088–1089 | Automatic search and literal coding

## Decision

Keep AST 1064. Mode 79 reduced size and time vs the reference on the
four combined development sets. Size regressed on easy and medium,
and the Silesia gate failed. This is an experimental router over Zstd
fast with a 1-byte tag, not an independent entropy codec. It has no
AST archive metadata, checksum, recovery or extraction logic. The
diagnostic AST 1064 adapter includes an 8-byte integrity field and
checks it on restore. No production format or settings were changed.

## Configuration fixed before Silesia

For a 4 MiB block sample 16 evenly distributed 128-byte windows. Compute
the sum of squared deviations from 128 over 16 high-nibble counts. If
below 8192, select mode 42, sparse search without literal compression.
Otherwise use 77 on over 75% printable ASCII, or 74 with the same sparse
search as 42 but allow Huffman compression. All three use 4 MiB history.
Fallback below 4 KiB is Zstd 1. The bitstream stores the actual method.
No filename or corpus feature is supplied. See routing.hpp. After the
screen, the automatic configuration was extracted to the same helper
for the adapter and the lab. The local no-argument test verifies byte
identity to the original manual methods including the small fallback.

## Full development data, 1088

NL Desktop, Core Ultra 7 265K, affinity 1 or FFFFF. Concatenate 1,000
numbered files per set in numeric order. Each 610,000,000-byte input is
split into 146 independent blocks with the final short block included.
Each codec has the same offset layout, hot worker pool, atomic queue and
start/finish barriers. Time compression and decompression separately.
Exclude loading, output poisoning and full byte comparison. One warmup
and four timed rotations per set and worker count. All 160 restorations
including warmups were verified. Compressed sizes were stable across
runs and worker counts. Times are sums of per-set medians in ms. These
are codec results, with external block lengths. The 20-worker queue
also applies to decode. This differs from the lzbench Silesia harness.

| Method | Bytes | 1 encode | 1 decode | 20 encode | 20 decode |
|---|---:|---:|---:|---:|---:|
| AST 1064 | 1,533,264,085 | 1688.508 | 703.694 | 148.821 | 97.338 |
| Zstd 1 | 1,546,740,345 | 1674.895 | 611.004 | 128.962 | 85.840 |
| Zstd 4 | 1,487,260,515 | 3018.297 | 635.129 | 530.044 | 92.964 |
| 79 | 1,529,597,353 | 1630.859 | 600.023 | 142.875 | 86.317 |

| Set | Bytes vs AST 1064 | Flat / printable / other blocks |
|---|---:|---:|
| Easy | +88,758 | 0 / 110 / 36 |
| Medium | +6,294,772 | 0 / 0 / 146 |
| Hard | -10,047,492 | 124 / 0 / 22 |
| Random | -2,770 | 146 / 0 / 0 |

The hard set accounts for the entire net size improvement. It took
214.339 vs 138.300 ms to encode on one worker and 27.285 vs 25.391 ms
on 20. On medium, mode 79 reduced encode and decode times vs 1064
but lost 6.29 MB. A combined score conceals these opposing effects.
The harness retains full input, restore and packed buffers, plus both
codec states. No independent per-codec memory comparison for this run.

## Silesia, 1089

Use the pinned executable, input, affinities and options from README.
The original optimized Zstd fast object is linked directly for this
adapter. Only the candidate was run. One trial per worker count with
the frozen Zstd thresholds. Verified the input SHA-256 and retained
the two CSVs, error streams and command file under AST Bench/research1075
(Results1089 and gate89). The measured DLL SHA-256 was
37942c51a6959d0b9b83cac7eb25e192343ce5f3d5c96bb3f88df7c9ce29e03a.
The static 948 label in lzbench identifies the plugin slot.

| Workers | Bytes | Encode MB/s | Decode MB/s | Decision |
|---|---:|---:|---:|---|
| 1 | 72,090,556 | 684.93 | 2,252.81 | Missed all three |
| 20 | 72,090,556 | 7,914.34 | 24,656.53 | Missed all three |

6,654,251 bytes above Zstd 4 and 3,728,673 above AST 1064. The gap to
Zstd 1 decode was below 1% in both cases. A single trial cannot establish
a robust difference that small. No per-file inference from these totals.

## Repeat and continue

Build as described in frontier.md. For the DLL also pass -Gate. This
creates gate/fw.dll without overwriting the reference. Copy the pinned
lzbench.exe beside the DLL. Preserve the existing reference measurements.

    start /b /wait /affinity 1 frontier.exe "<Baseline>" --full 1 > one.csv
    start /b /wait /affinity FFFFF frontier.exe "<Baseline>" --full 20 > multi.csv
    py -B full.py results/1088

Next isolate high-entropy regions containing small structured islands.
Count exact match coverage and literal savings separately before adding
another search pass. Compare against both 1064 and 79 on the same blocks.
The hard set suggests a missed reference opportunity. The aggregate data
do not identify which references account for the difference. Keep the
new design independent of Silesia and reserve fresh files for validation.

