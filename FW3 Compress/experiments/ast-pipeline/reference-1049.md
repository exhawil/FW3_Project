# AST reference extension experiments 1047–1049

NL Desktop, Core Ultra 7 265K, RAM inputs. These are paired diagnostics against
the current encoder. The frozen competitor measurements were left untouched.

1047 and 1048 rotate eight implementations through eight rounds on logical CPU 0.
Each scans 0000.bin (200,000,000 bytes) in 1 MiB frames with 8 MiB history resets.
This forces ordinary splitting even on data the full encoder may store directly.
Command and literal digest checks passed. 1047 tried two half-length rejection
rules, wider comparisons and bit scans. 1048 variant 6 derives the tag from
the existing hash, compares 32 bytes at a time, uses bit scans on mismatched
words and checks the required left extent after extending right. That probe
only applies when short engine sequences are not being collected.

| 1048 median ms | Control 0 | Control 7 (same code) | Variant 6 |
|---|---:|---:|---:|
| Easy | 14.625 | 13.522 | 12.116 |
| Medium | 18.484 | 18.326 | 17.547 |
| Hard | 14.224 | 14.616 | 14.056 |
| Random | 11.942 | 11.718 | 11.823 |

1049 compares that combination with the original in one executable, alternating
order after a warmup pair. Each set contains 1,000 files and 610,000,000 bytes.
Only encoding is timed. Archive sizes and record digests matched and every
restore passed byte comparison.

| Set | Workers | Control ms | Candidate ms | Faster pairs | Archive bytes |
|---|---:|---:|---:|---:|---:|
| Easy | 20 | 40.251 | 40.291 | 2/6 | 52,647,496 |
| Medium | 1 | 968.569 | 964.089 | 2/4 | 267,257,680 |
| Medium | 20 | 73.139 | 73.593 | 2/6 | 267,257,680 |
| Hard | 20 | 38.313 | 38.138 | 2/6 | 598,918,566 |
| Random | 20 | 31.670 | 31.739 | 3/6 | 610,072,001 |

Keep the existing implementation. No row improved in a majority of pairs.
The bit scan directions in the experiment assume little-endian words.
Local CSVs and experimental sources are in AST Bench/reference-1049.
