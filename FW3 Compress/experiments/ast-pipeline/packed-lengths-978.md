# AST 967–978 — byte-sized length coding

967 counted 156,505 explicit medium offsets equal to the third recent
distance, out of 31,311,025 decoded sequences. 968–970 tested packing
sequence stores, combined length checks and moving the second hash load.
None reliably beat both controls. 971–973 tried encoding eligible second
distances with repeat codes. The unrestricted version saved 20,392 bytes
on medium but added 44 bytes on easy. No wire changes adopted. 974–975
tested histogram row counts, counter widths and reduction order without
consistent gains.

976 narrowed sixteen literal lengths and match bases together if all fit
in a byte. 977 replaced the long part of each byte ramp with a nibble
lookup. The high nibble selects a plateau for each field. Short codes
still take the minimum of that plateau and the original ramps. Every
shift masks out bits from its neighbor. In an early rejected variant
cross-byte bits selected the wrong LL entry. The test now checks all
65,536 byte pairs and a single 256 in every position of either field.
Wider batches, long length corrections and the scalar path are unchanged.

Desktop Core Ultra 7 265K, logical CPU 0, live calls with five conversions
per visit, rotating eight implementations. Compared each code array with
the pinned scalar reference. Times in ms sum the visits divided by five,
including timer overhead on warm inputs. The original code occupied slots
0 and 7. Slot 1 was integrated.

| Input | Sequences | Control 0 | Control 7 | 977 slot 1 |
|---|---:|---:|---:|---:|
| Easy | 15,446,942 | 3.5754 | 3.5756 | 2.9699 |
| Medium | 31,310,783 | 7.2371 | 7.6220 | 5.1921 |
| Hard | 304,599 | 0.0782 | 0.0767 | 0.0721 |
| Random | 0 | — | — | — |
| Silesia | 11,603,727 | 2.6599 | 2.6672 | 1.9076 |

978 linked the integrated and original converters in one executable.
Each set used filename-sorted 8 MiB records, Silesia 4 MiB records.
One warmup pair then four alternating pairs, persistent workers, one
worker pinned to logical CPU 0 or twenty unrestricted workers. Reference
records restored to the original input. Every timed record matched its
reference length, digest and compressed bytes. Median RAM encode times
in ms exclude input loading and output comparisons.

| Input | 1 before / after | 20 before / after |
|---|---:|---:|
| Easy | 494.191 / 493.400 | 39.032 / 39.016 |
| Medium | 1040.329 / 1038.818 | 78.640 / 78.706 |
| Hard | 133.826 / 135.427 | 26.549 / 26.473 |
| Random | 94.426 / 94.963 | 19.212 / 19.428 |
| Silesia | 351.897 / 353.246 | 31.225 / 30.039 |

The code conversion wins do not establish an overall speedup. The
unaffected random control varied by over 1% at twenty workers. All 25
Release tests passed. Raw diagnostics are under AST Bench/packed-978.
