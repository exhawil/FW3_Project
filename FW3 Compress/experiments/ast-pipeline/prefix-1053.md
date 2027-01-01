# Paired prefix lookup, 1050–1053

Desktop Core Ultra 7 265K, logical CPU 0. Search times only, in ms.
Replay the first three large files of each set (400 MB combined) and
Silesia. Each function receives a snapshot of the same live table and
repeat distances. Copying the snapshot and checking results are outside
the timer. These runs do not update the full archive benchmarks.

1050 failed. The shifted multiply must discard the extra low byte for
the first hash and both low bytes for the second. Discard all timings.
The revised harness checks all eight outputs against the first in the
rotation, including tail size, repeat distances, hash table, sequence
definitions and literal bytes. The last output also goes through the
live encoder comparison. Each encoded record is decoded and compared.

1051 tested reading from q-1, combining the previous byte and both
six-byte keys, and using a wider XOR to resolve short repeat matches.
Medium controls were 378.591 and 385.448. Best candidate was 391.796.
1052 moved repeat checks before table reads, moved the next key load
earlier and tried branchless validity tests. Medium controls were
379.397 and 383.947. Moving the key load earlier was closest at 387.044.

1053 placed that candidate at slots 0, 3, 4 and 7 and the original at
1, 2, 5 and 6. The starting slot advances by five modulo eight per
eligible call. Values are means of four slot totals from one replay,
not independent repetitions.

| Input | Paired calls | Original | Earlier load | Time change |
|---|---:|---:|---:|---:|
| Medium | 4102 | 372.024 | 376.726 | +1.26% |
| Easy | 1271 | 10.114 | 10.223 | +1.08% |
| Hard | 675 | 16.150 | 16.378 | +1.41% |
| Silesia | 713 | 59.399 | 60.013 | +1.03% |

All three corrected runs reported zero mismatches. No candidate qualified
for whole-archive testing. Retain the existing prefix loop. The spread
among identical slots on medium is about 0.9%, so close results warrant
mirrored placement before advancing. Local sources and raw logs are in
AST Bench/prefix-1053.
