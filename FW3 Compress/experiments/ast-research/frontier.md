# 1082–1087 | What can block selection actually buy?

Run the frozen Silesia test only for a complete automatic candidate.
These diagnostics instead use 50 independent 4 MiB development blocks
on NL Desktop, Core Ultra 7 265K, logical processor 0. Take blocks from
0000.bin through 0003.bin at 0, 1/3, 2/3 and the end of the legal start
range (rounded down), for easy, medium and hard. For random take only
the first block from 0000 and 0001. The combined sample intentionally
underweights random. No disk time. Rotate methods, compare every output
to all input bytes and sum per-block medians of three trials. Decode
starts with a freshly filled output buffer. The same contexts serve
repeated calls. This is a codec measurement with external block lengths.
A byte of method information is included for every alternative. Mode 0
includes its native hash, the other codecs have no additional hash.
For a checksum-equivalent archive comparison use the separate pipeline.

## Bound

From this directory run `py -B bound.py results/1084.csv`. Times E and D
are the summed per-block medians for Zstd 1. For each block i and method
j, measure n bytes, t encode microseconds and u decode microseconds.
For any nonnegative a,b and any selection satisfying both budgets,

    total bytes >= sum_i min_j(n_ij + a*t_ij + b*u_ij) - a*E - b*D

The script searches a grid of weights with integer arithmetic and rounds
the lower bound up. No claim that the grid finds the tightest bound.
This allows perfect foresight and zero routing overhead. It excludes
cross-block sharing and algorithms with different costs. It is a
certificate for the recorded numbers only. Times vary between runs.
Do not interpret the gap as an achievable size or a bound on Silesia.

## Method map

| ID | Coding |
|---|---|
| 0 | AST 1064 via the original DLL |
| 1–4 | Zstd 1–4 |
| 5, 6 | LZ4 default and Store |
| 7, 8, 9 | Fast 6/15, dfast 6/15/13 and 6/17/13 on level 1 |
| 10, 11 | E8/E9 normalization, Zstd 1 and 4 |
| 12, 13 | Add long conditional jumps and common RIP-relative memory operands |
| 14, 15 | Same bytes as 12 and 13 using vector search and fused copy |
| 16, 17 | Vector transform then modes 7 and 8 |
| 18, 19 | Vector transform then Zstd 2 and 3 |
| 20, 21 | Level 1 with 4 MiB history, level 4 with 512 KiB history |
| 22–27 | Fast with 4 MiB history, (key length, hash log) = (7,16), (7,18), (6,14), (6,16), (5,16), (5,14) |
| 28, 29 | Vector transform then 22 and 25 |
| 30–35 | Single probe per adjacent pair, hash log 16, keys 7 then 6. For each key test first byte, larger byte and higher hash rank |
| 36–41 | Same at hash log 18 |
| 42, 43 | Stock fast with target length 2 at hash log 16 and 18, seven-byte key |
| 44–52 | Seven-byte key, hash logs 15,16,17. Each triplet uses a different strategy on nearly uniform input (target length 7, 19, or paired first-position selection with a six-byte key) |
| 53–61 | As 44–52, with literal compression explicitly enabled |
| 62–75 | As 30–43, with literal compression explicitly enabled |
| 76 | 22 with literal compression disabled |
| 77, 78 | Mode 20 with hash logs 15 and 17 |

The vector filter transforms only sign-extended operands in a 25-bit ring,
but skips every recognized operand even on a failed sign test. This keeps
the inverse synchronized. AVX2 comparisons form masks over 32 starts.
Consume hits in order, cancel overlapping starts and handle the crossing
operand before moving to the next stripe. The tail uses global offsets.
The no-argument self-test compares scalar and vector results at 8,256
length/phase combinations. The timed runs additionally compare both
transformed buffers before timing for every source block.

## Experiments

* 1082 had 14 modes. The 105,017,992 byte size budget was reachable
  without any time constraints. With both time constraints even the
  lower bound was 108,008,575. Mixing these modes alone cannot pass.
* 1083 added six modes. Medium, 64 MiB, scalar 13 vs vector 15,
  241.510 / 108.998 vs 183.840 / 50.736 ms. Both 24,728,300 bytes,
  against 26,341,361 for Zstd 4. The vector filter costs too much
  decode time for a universal default. The combined lower bound fell
  only 37,887 bytes against the first 14 modes in the same run.
* 1084 varied search depth, key length and history. Medium block 1
  went from 2,341,621 to 2,341,622 bytes with history alone. Growing
  the hash table from 16,384 to 65,536 slots as well gave 1,428,153
  bytes and reduced both times. Over all medium blocks the larger
  table cost 8.7% in encode time vs mode 1. Avoid extrapolating from
  a single block. Combined gap with 30 modes at least 2,230,003 bytes.
* 1085 added the independent paired parser in paired.cpp. Reuse the
  existing Zstd history and sequence store. Match any hit by direct
  byte comparison, plus a separate repeat-distance check. The best
  size-only selection over 44 modes was 103,372,557. Under both time
  budgets even the lower bound was 107,054,981 (+2,036,989). For the
  original 14 modes in this same run it was 107,972,760.
* 1086 samples four 128-byte regions per Zstd block. For 16 upper-nibble
  counts use sparse search if the sum of squared deviations from 32 is
  below 1536. This is a heuristic, not a randomness test. Keep searching
  for exact matches even on near-uniform distributions.
* Important confound in 1085 and 1086. The research dispatcher uses a
  nonzero targetLength for modes 30–52. The pinned implementation in
  zstd_compress_internal.h, ZSTD_literalsCompressionIsDisabled, also
  uses that setting to disable Huffman literals in fast strategy. The
  paired parser and the uncompressed literals both affected timings.
  The data in those runs are valid for the combinations tested. Avoid
  attributing the whole decode speedup to the parser.
* 1087 controlled the literal coder. On medium, stock 22 and adaptive
  54 both produced 29,352,109 bytes at 37.002 and 37.026 ms decode.
  With Huffman disabled 76 and 45 both produced 33,372,154 bytes at
  23.309 and 23.373 ms. Here the literal coder explains the difference.
  On hard the control 74 and 42 only differed by 2,000 bytes while
  encoding took 26.226 vs 18.750 ms. This motivates testing a separate
  literal decision on blocks with a nearly uniform histogram.
* For 1086, hold- consists of the first and last 4 MiB from files
  0004–0010 in each set. Mode 45 was selected before exposure. 1087
  retested these and added new- with midpoints of files 0000–0003 and
  the three interior quarter points of 0004 and 0005 (fractions of
  the legal start range). The new regions are disjoint from this
  series' prior probes. For new- the preselected 54 saved 460,726
  bytes and 4.361 ms decode vs AST, but added 5.009 ms encode.
  None of these subsets is held out for future tuning.

## Reproduction

From the x64 VS developer shell, run build-frontier.ps1 with -Llvm
pointing to the NDK 28.2.13676358 LLVM bin folder, -Lzbench to the
checkout in README, -Objects to the optimized 948 codec object folder
and -Scratch to the 1064 adapter directory containing fw.dll, fw.lib
and codecs.h. No external source file is edited. The C bridge includes
the pinned Zstd fast implementation in place of zstd_fast.obj.
The Windows diagnostic targets Alder Lake and requires AVX2. Use only
the isolated lab binary, with known benchmark inputs.

    frontier.exe
    frontier.exe <Baseline> > screen.csv
    py -B bound.py screen.csv
    frontier.exe <Baseline> --all > all.csv
    py -B bound.py all.csv

The default is the 1087 selection. --all runs modes 0–78 over the
development set. The numbers in results/1082.csv through 1087.csv are
from their corresponding builds. The original 1082–1087 executables
are under AST Bench/research1075 on the development PC.

