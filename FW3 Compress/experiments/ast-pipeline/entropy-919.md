# AST 914–919 — entropy writer experiments and timing drift

914–917 rotated eight FSE implementations on actual calls during RAM archive creation. The medium input issued 7,710 calls for 31,261,591 sequences. The controls took 111.064–113.403 ms. Changes to state indexing, masks, packing and flushing produced no consistent benefit.

918–919 rotated eight Huffman implementations per run and compared the returned size and output against the control. Medium emitted 230,086,805 input literal bytes, including 189,252,594 with table log 11. Changing position bookkeeping, splitting the dependency chains differently and widening the groups with a conditional half-group fallback all lost time. In 919 the control took 79.339 ms and the best widened candidate 82.915 ms. No writer changes adopted.

## Fixed RAM records

The 913 code in the incremental records900 Release build ran each 610 MB set once per thread count. Totals in ms, excluding loading, planning and verification. Earlier results retained from reference-search-890.

| Code | Encode 1 | Encode 20 | Decode 1 | Decode 20 | Payload bytes |
|---|---:|---:|---:|---:|---:|
| 107 | 4466.644 | 804.423 | 1474.015 | 304.904 | 1526845942 |
| 890 | 2893.964 | 590.165 | 1014.014 | 240.456 | 1528780844 |
| 913 measured in 919 | 4494.712 | 939.952 | 3539.485 | 304.706 | 1528780844 |

107 used different grouping. Both recent builds use Release /O2 /Ob2 /DNDEBUG. The anomalous decode times warranted a separate 50 MB medium probe on logical CPU 4 with the two executables in ABBA BAAB order. Decode varied from 45.245 to 91.609 ms within 890 and 45.674 to 86.337 ms within 913. Both produced 21,959,253 bytes. This does not isolate the cause of the full-set slowdown. Do not extrapolate the probe or attribute the historical elapsed-time gap to code alone.

Raw results under AST Bench/entropy-919. The probe's first field names the build directory (900 contains 913), followed by the records columns excluding set.
