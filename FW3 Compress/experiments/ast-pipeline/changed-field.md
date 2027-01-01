# AST 826 — Reusing the first mismatch

The scheduler already groups equal lengths in a worker's decoded history.
For a 512 B to 1 MiB record, the planner can retain one candidate from
the exact-match search. If the immediately preceding sample misses, two
quarter-point probes allow edits at the start, middle or end. The mismatch
scan proves the prefix. A suffix comparison beyond a 16-byte gap and a
short backwards check prove the remainder. Exact matches further back
still take precedence. Spans shorter than 160 bytes must fit inside the
literal budget. Otherwise use the regular encoder.

TreeEncoder emits one or two existing tag-128 references and a Store
frame for the intervening bytes. No new decoder path, thread, file read,
or archive version. This bypasses normal anchor insertion for these
records, so later partial matches may differ. The bound on the gap is
a speed heuristic and does not guarantee the shortest encoding.

## In-memory tree encode

Alternate off/on in the same executable after warmup, 12 pairs per
thread count. Verify decoded data outside timing. Read the first 10,000
bytes from fixed-set files 0011, 0035, … and make 24 copies per file
with byte 1234 set to the low byte of the file index. 768 records total.
Unique uses consecutive random-set inputs without changes. Medians in ms.

| Derived data | 1 thread off → on | 20 requested off → on | Output bytes off → on |
|---|---:|---:|---:|
| Easy | 2.324 → 1.333 | 2.015 → 1.802 | 166450 → 103135 |
| Medium | 2.307 → 1.576 | 2.073 → 1.938 | 231428 → 213819 |
| Hard | 1.421 → 0.877 | 1.536 → 1.482 | 376666 → 376666 |
| Random | 1.417 → 0.860 | 1.382 → 1.322 | 376666 → 376666 |
| Unique | 2.149 → 2.130 | 1.582 → 1.623 | 7721210 → 7721210 |

Unique won 6/12 pairs at 20 threads. No consistent speedup there.
The 17-byte span and two distant changes kept the same output sizes.

## Fixed CLI control

Release 824 → 826, five alternating warm pairs, 20 threads, 1,000 files
and 610 MB each. Process startup and output included. Archive metadata and
encoded payload fingerprints match after ignoring physical write order.

| Dataset | Median ms | Bytes |
|---|---:|---:|
| Easy | 161.94 → 162.02 | 52649374 |
| Medium | 250.02 → 250.74 | 269046527 |
| Hard | 231.78 → 232.67 | 598985778 |
| Random | 228.83 → 227.13 | 610073755 |

824 extracted all four 826 outputs with matching SHA-256 and mtimes.
A separate 768-file mixed-position edit set passed both directions
(160189 → 123408 bytes). Release selection, corruption, interruption and
recovery passed, as did all 25 CTest cases. Raw measurements and the
test harness are in AST Bench/changed-field-826.
