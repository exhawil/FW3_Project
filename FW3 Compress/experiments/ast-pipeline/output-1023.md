# AST 1013–1023 — mixed Store output

Desktop Core Ultra 7 265K, identical 610,000,000-byte sets of 1,000
files. Inputs and output capacity in RAM before timing. Includes metadata,
index, worker startup, encoding and writing the memory archive. Decode,
validation and file I/O outside timing. No disk throughput claim.

1014 instrumented the 76 independent records covering 600 MB of large
files. Four workers encoded both hard and random under a 20-worker
request. Extending the lifetime of ordinary stored views alone changed
neither borrowed count (268,874,368 hard, 593,708,544 random). Summed
hard worker times were about 151 ms before commit and 38 ms in commit.
Those sums overlap across workers.

1015 deferred final assembly of literals between references, saving 2.9%
on hard. 1016 allowed the pool to grow at savings over 1/256, saving
12.2%. 1018 kept ordinary borrowed views with that threshold, saving
18.9%. Combining both with deferred assembly in 1017 saved 26.3%.
Starting at the first deferred frame in 1019 did not improve on 1017.
1020 tested the combined prototype at 8/12/16/20 workers and saved
27.1/29.4/27.2/24.7% respectively on hard in three alternating pairs.
1021 left borrowing enabled during ordinary expansion and saw regressions
on easy and medium. The final scheduler distinguishes sparse references
from ordinary expansion. Only the former keeps borrowing once expanded.

## 1022 paired diagnostics

One warmup pair and six timed pairs per set, alternating order at 20
requested workers. Both branches share the new descriptor layout. The
control disables sparse expansion and deferred split payloads. Medians
in ms, lower is better.

| Set | Control | Candidate | Faster pairs | Bytes both |
|---|---:|---:|---:|---:|
| Easy | 41.169 | 41.389 | 4/6 | 52,647,496 |
| Medium | 77.671 | 77.006 | 4/6 | 267,257,680 |
| Hard | 51.034 | 38.191 | 6/6 | 598,918,566 |
| Random | 31.693 | 31.617 | 4/6 | 610,072,001 |

## 1023 standalone check

CMake Release ast_memory_test, one measured pair after warmup. Resident
path only below. Its serial-output comparison is a different path, not
the previous version. Every run compared logical compressed digests and
archive size, read the index, restored and compared all input bytes.

| Set | 1 worker ms | 20 requested ms |
|---|---:|---:|
| Easy | 511.176 | 40.856 |
| Medium | 1012.490 | 77.562 |
| Hard | 126.421 | 40.546 |
| Random | 66.592 | 31.446 |

25/25 CTest cases passed. splitOutputViews checks deferred headers, a
two-gap frame, short destination rejection, guard byte, exhausted slice
storage fallback, byte identity with ordinary assembly and both ramp
decisions. The new queue signal requires both resident input and memory
output. The archive format, decoder and disk scheduling are unchanged.
Local evidence under Documents/FW3 Data/FW3 Compress/AST Bench/output-1023.
