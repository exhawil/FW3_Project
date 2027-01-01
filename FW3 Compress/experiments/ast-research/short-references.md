# 1099–1103 | How much can be recovered after parsing?

Keep production 1064 unchanged. These experiments alter the wire format.
Use only the generated 64-bit lab tools with trusted inputs. They do not
produce interoperable Zstd frames and are not untrusted file readers.

## Measurement

NL Desktop, CPU 0. Same first three 16-block sets as 1092 (see frontier.md).
Each is 64 MiB in memory. Three rotations per block. All 6,336 timed
round trips passed a full byte comparison outside the timed sections.
Sum the per-block medians. Mode 0 here is always the routing.hpp control
(79 in 1092). Every control block length agrees with 1092. Sizes include
the one-byte profile slot, section headers, tables, escapes and payload.
Block boundaries come from the harness. No external dictionaries or
additional integrity field. The instrumented builds include counters
and scratch buffers. Compare times only within each executable. These
diagnostics do not measure peak RSS, archive I/O or parallel performance.

| Medium | Mode | Bytes | Encode ms | Decode ms |
|---|---|---:|---:|---:|
| 1099 control | 0 | 30,103,948 | 95.867 | 36.318 |
| Direct short references | 1 | 29,032,848 | 217.920 | 63.420 |
| Inferred references | 4 | 29,935,365 | 173.185 | 197.757 |
| 1100 control | 0 | 30,103,948 | 95.825 | 36.209 |
| Stride four | 11 | 30,097,528 | 121.487 | 45.971 |
| 1101 control | 0 | 30,103,948 | 95.971 | 36.317 |
| Frequent-value bitmap | 16 | 29,847,013 | 101.406 | 41.895 |
| 1102 control | 0 | 30,103,948 | 97.454 | 39.121 |
| Aligned distance | 1 | 30,111,228 | 113.012 | 42.979 |
| Previous distance residual | 8 | 30,092,194 | 107.131 | 40.242 |
| 1103 control | 0 | 30,103,948 | 95.456 | 36.267 |
| Even and odd | 17 | 30,129,621 | 98.326 | 39.128 |
| Nibble pairs | 21 | 31,107,182 | 97.965 | 39.363 |

## What failed

* 1099. Work on concatenated unmatched bytes inside each Zstd block.
  Substitute short references before four-stream Huffman coding. 1–3
  store FE followed by a 16-bit length and distance (12 distance bits
  and minimum length 4, 14 and 5, 12 and 5). 4–6 infer the distance
  from a shared table addressed by the preceding 2–4 bytes and store FE
  plus length. Zero escapes FE. 7 measures fresh Huffman tables alone.
  Mode 1 covered 7,323,087 bytes with 1,608,226 references. A second
  parse more than doubled encode time. Reconstructing the table at
  decode made even the simplest inferred variant over 5 times slower.
* 1100. One packed key/position per slot. 8–11 vary stride 1–4, 12
  quarters the table at stride 2. 13–14 encode a fixed length of four
  with an eight-bit distance at strides 1–2. Sparse probing sacrificed
  most of the gain before reaching the control's speed.
* 1101. 15 removes zeros and 16 removes a sampled frequent value.
  SSSE3 shuffles pack and scatter eight lanes at a time. Huffman,
  raw or constant coding per stream. The refs and copied fields count
  masks and removed bytes. Extra reconstruction costs 5.578 ms in 16.
* 1102. Use offset symbols 23–31 unused in independent 4 MiB frames.
  Modes 1–6 shift aligned distances by 2,3,4,5,6,8 bits for quotient
  widths 5–13. Modes 7–10 encode zigzag deltas from the previous
  explicit offset within the compressed block, biased by 4, with at
  least 2,4,6,8 bits saved respectively. Repeat offsets stay intact.
  Counters cover decoded commands only. In mode 1 gross extra-bit savings
  were 894,320 bits. Other costs including the new symbol distribution
  consumed 119,070 bytes, leaving a 7,280-byte loss. Even mode 8 saved
  only 11,754 bytes net. Timing excludes writing and reading the outer
  mode byte in this diagnostic. The encoder reserves 256 KiB for offsets.
* 1103. Reversible adjacent-byte permutation with two separate entropy
  streams. Mode 17 splits even and odd bytes. 18–24 also exchange 1–7
  low bits of each even byte with the same number of high bits of its
  neighbor. AVX2 and scalar tail. The simple split already loses on
  medium. Exchanging four bits added another 977,561 bytes.

Literal alternatives use a reserved three-byte marker, method byte,
three 24-bit lengths and optionally a pivot. Skip short sections, disabled
literal compression and alternatives larger than or equal to raw. There
is no comparison against the normal compressed size at encode time.

## Decision bound

Allow perfect free selection of the smallest measured whole-block result
across these five experiments. No time limit. This is a lower bound for
that finite choice set only. It excludes combining methods within blocks.

| Input | 79 | Best possible | 1092 Zstd 4 | Still over |
|---|---:|---:|---:|---:|
| Easy | 5,550,218 | 5,526,825 | 5,315,202 | 211,623 |
| Medium | 30,103,948 | 29,032,848 | 26,341,361 | 2,691,487 |
| Hard | 65,380,648 | 65,357,881 | 64,972,607 | 385,274 |

Reject all five for adoption. Do not spend another Silesia run or tune a
selector for this group. Next isolate which profitable short matches
were already available at the first probe but rejected, skipped by step
size, or evicted. Count these in the original match loop before pursuing
another parser. The lack of recoverable gain after parsing is the reason
to move this work earlier.

## Reproduction

Use the four paths in frontier.md with build-phrases.ps1 and
build-distance.ps1 in the x64 developer shell. Both generate private C
sources in scratch, link to the optimized 948 objects and run self-tests.
The archived executables and per-run sources are under AST Bench/research1075.
The current phrase driver consolidates previous mode lists. From scratch,
capture each command's stdout to the corresponding numbered CSV.
Run pinned to CPU 0 as in 1092.

    phrasebench.exe <Baseline> --explicit
    phrasebench.exe <Baseline> --stride
    phrasebench.exe <Baseline> --bitmap
    distance.exe <Baseline>
    phrasebench.exe <Baseline>

From the source directory run the first command for each CSV, then the
second. The checks require the original 1092.csv from the same dataset.

    py -B phrases.py results/1099.csv
    py -B phrases.py --bound results
