# Candidate verification and relative targets, from 1158

Build with build-frontier.ps1 -Segments. Use the optimized 948 objects,
Core Ultra 7 265K and affinity 1 as in history.md. The control is 420.
For each screen, run frontier.exe <Baseline> FLAG and save stdout as
results/ID.csv, then py -B matches.py results/ID.csv. Each input class
contains 16 samples of 4 MiB. Rotate the order three times. Times below
sum per-frame medians. Compression and decompression use RAM. A separate
comparison checks every output byte. The outer size includes a type,
original XXH3 and inner codec tag. As before, frame lengths are external.
Keep all experiments separate from release 1064 and the frozen Silesia
results. Durable build copies are in AST Bench/research1075/<ID>.

## 1158 | --packed

Can a cheaper candidate check preserve the exact sequence stream?
Use one-based positions less than 2^22 and a 10-bit tag in a 32-bit
entry. With lower <= position, unsigned (now - old - 1) < position - lower
restricts old to the same tag and a valid position in [lower, position).
Even the smallest lower is one, rejecting empty entries. Never load a
candidate before the bounds check. The 18-bit bucket and 10-bit tag
give the top 28 bits of the 48-bit product. Equal low 32 input bits
give equal low 32 product bits. Multiplication by an odd constant is
bijective modulo 2^48. Thus a four-byte check suffices. In a wider slot
the low 32 input bits and the bucket alone also suffice.

2,160 round trips. All compressed bytes matched 420. On medium each
result totals 27,005,724 bytes. Time in ms. Odd/even pairs 433–444
compare six-byte and four-byte verification respectively.

| Modes | Probe | Medium encode |
|---|---|---:|
| 420 | Unmodified | 110.300 |
| 433/434 | Separate tests with block range guard | 112.719 / 112.751 |
| 435/436 | Packed difference, frame address | 115.289 / 116.376 |
| 437/438 | Packed difference, relative address | 117.846 / 117.490 |
| 439/440 | Separate tag and unsigned range | 113.446 / 113.478 |
| 441/442 | Reject both before testing left | 115.346 / 116.807 |
| 443/444 | Select one address, retry right on collision | 113.722 / 116.676 |
| 445/446 | Double-width slot, short circuit / eager | 119.220 / 116.475 |

Reject all. No variant won more than one of 16 medium frames. Even
the small refactor in 433 cost 2.2%, so code layout is a confounder.
The paired numbers give no evidence that the four-byte check helps.
The first report reader erroneously required 406 when 420 appeared as
a control. Restrict that comparison to the original 1155 matrix.


## 1159 | --targets

1083's extended branch transformation was expensive. Revisit it with a
different parser, narrower instruction classes and a 64-byte AVX2 scan.
Force the transform on profile 74 only. The selector and scratch copy,
outer original-byte checksum and inverse transform are timed. The frame
uses outer IDs 224–237. An initial 160–173 allocation collided with old
probe IDs. The built-in tests rejected that build before measurement.
The corrected self-test exercises all sizes 0 through 320 on an opcode-heavy
alphabet, checking both scalar and SIMD paths for 448–460. All 2,160
timed frames also round-tripped. All non-74 frames matched 420 exactly.

| Medium, 64 MiB | Bytes | Encode ms | Decode ms |
|---|---:|---:|---:|
| 420 | 27,005,724 | 108.817 | 36.916 |
| 447 previous vector transform | 25,439,614 | 121.338 | 49.036 |
| 448 calls only | 25,954,252 | 117.126 | 42.008 |
| 449 calls and jumps | 25,953,938 | 118.032 | 42.779 |
| 450 plus RIP-relative memory | 25,295,565 | 118.511 | 43.699 |
| 451 plus long conditional jumps | 25,439,614 | 119.705 | 45.292 |
| 457 like 450, exclude local 256 | 25,250,512 | 119.744 | 45.067 |
| 459 like 450, exclude local 4096 | 25,291,495 | 120.203 | 45.550 |

452–455 reverse the three low bytes after relocation. All four grew.
456,457,458 leave [-256,256) unchanged for the 449,450,451 opcodes.
459 and 460 leave [-4096,4096) unchanged for 450 and 451. A rotation
on the remaining domain preserves membership in both directions. 457
saved 6.50% against 420 but cost 10.0% encode and 22.1% decode.
450 reduced every medium frame, with individual savings ranging from
8,255 to 208,226 bytes. Its small losses on easy and hard and its
per-frame latency motivate local decisions. None is a general default.


## 1160 | --tiles

Use 450 only on selected tiles. 461–464 use 4 KiB, 465–468 use 16 KiB
and 469–472 use 64 KiB. Each group requires 1, 3, 6 or 12 sign-extended
operands in 384 sampled positions spread over four windows. The filter
uses frame coordinates, ignoring operands straddling a tile boundary.
Include one bit per tile rounded to whole bytes. With no active tiles,
return to the original 420 route. Private outer IDs 238–249. 2,160
verified round trips.

| Medium | Bytes | Encode ms | Decode ms |
|---|---:|---:|---:|
| 420 | 27,005,724 | 109.030 | 36.876 |
| 450 | 25,295,565 | 119.091 | 43.959 |
| 465 | 25,290,542 | 117.246 | 42.690 |
| 466 | 25,316,658 | 117.496 | 42.253 |
| 467 | 25,471,006 | 116.552 | 41.512 |
| 468 | 26,103,201 | 113.661 | 39.435 |
| 470 | 25,336,421 | 117.403 | 42.254 |

466 retained 98.8% of 450's savings. 468 kept only 52.8%. Reducing
the active area helps, but even 468 is slower than 420. 466 added 348
bytes on easy. 467,468 and 470 matched easy and hard sizes.


## 1161 | --tile-keys

Can longer matches after relocation pay for cheaper search? Keep 466's
selector. Only frames actually filtered use the experimental index.
473–476 use a 1 MiB table and 48, 52, 56 or 60 key bits. 477–480 halve
that table. 481–484 keep 1 MiB and advance three bytes instead of two
on a short miss. For 60 bits load the second key separately. Both
addresses are inside the original twelve-byte guard. 2,160 verified
round trips. 473 matched 466's sizes. Tiny timing changes between
these equivalent versions illustrate the noise in this screen.

| Medium | Bytes | Encode ms | Decode ms | Faster encode frames vs 420 |
|---|---:|---:|---:|---:|
| 420 | 27,005,724 | 110.179 | 36.936 | — |
| 466 | 25,316,658 | 118.073 | 42.542 | 0 |
| 475 | 25,933,955 | 109.722 | 41.411 | 12 |
| 476 | 26,433,535 | 107.510 | 41.261 | 15 |
| 480 | 27,140,376 | 105.203 | 41.589 | 14 |
| 482 | 26,276,910 | 105.113 | 42.186 | 15 |
| 483 | 26,411,432 | 103.144 | 41.859 | 15 |
| 484 | 26,879,692 | 99.913 | 41.532 | 15 |

Select 475 and 483 for full evaluation. Require active 16 KiB tiles
covering at least a quarter frame (count the last tile at its nominal
size) to avoid changing search on predominantly unrelated inputs.
These gated versions are 485 and 486. The decoder reads the same
outer ID 243 as 466. No parser parameters need to be saved.
In the harness the self-test now derives map length from the stored
filter ID even if the requested search policy differs.

## 1162 | --tiles-full

Desktop 265K. Use frontier.exe <Baseline> --tiles-full W for W=1 and
20 with affinity 1 and FFFFF respectively. Save as one.csv and multi.csv.
Measure --peak W M in separate medium processes for each method M in
table order and each worker count, appending to peak.csv with header
workers,mode,bytes,peak_ws,peak_commit. Use py -B full.py results/1162.
Resident 610,000,000 bytes per group, 146 frames. Rotate four methods
with a warmup and four timed trials. Medians in ms. Unfiltered frames
also had to match 420 byte for byte. Check 420 against 1156's sizes.

| Medium | Bytes | 1 encode | 1 decode | 20 encode | 20 decode |
|---|---:|---:|---:|---:|---:|
| 420 | 245,639,380 | 1027.876 | 354.091 | 74.312 | 26.415 |
| 466 | 226,979,613 | 1122.096 | 418.768 | 89.325 | 36.645 |
| 485 | 232,676,764 | 1057.729 | 409.313 | 85.174 | 35.368 |
| 486 | 236,903,369 | 987.981 | 409.035 | 80.161 | 35.164 |

466 transforms all 146 medium frames plus seven easy and four hard.
485 and 486 transform 144 medium frames and zero in the other groups.
486 savings are 8,736,011 bytes and 39.895 ms single-worker encode.
20-worker encode increases by 5.849 ms, decode by 8.749 ms. Across
2.44 GB the per-set medians sum to 1557.772 / 642.448 ms at 1 worker
and 151.316 / 95.606 ms at 20. Control 1601.007 / 589.272 and
145.173 / 87.011. Peak process working set on medium for 420 and 486
was 1832.570 and 1832.586 MiB at one worker, 1939.371 and 1938.406
at 20. Includes the resident input, output and compressed buffers.
The harness already allocates a 4 MiB scratch area per worker. The
transformed path needs that area. These numbers do not imply zero
additional scratch compared with a standalone unfiltered engine.

In addition to 160 full timed/warmup round trips and eight peak runs,
the self-test forces the filter on six synthetic lengths up to 4 MiB.
Reject truncation, short output, a changed active tile bit and a
changed checksum. No file format change in production.


## 1163 | Separate local inputs

Local i7-12700H, affinity 1. Use frontier.exe --target-check with
the four full paths below in order, redirect to results/1163.csv and
run py -B target-check.py results/1163.csv. No files are executed.
Separate paths are not a guarantee of unique underlying bytes. Treat
these samples as spent. Test complete files in 4 MiB frames with a
separate decoder, one warmup and eight rotating trials. Compare all
restored bytes outside timing. 144 verified file round trips. Each CSV
row includes the byte length and XXH3 of the input for reproducibility.

    C:\Program Files\nodejs\node.exe
    C:\Program Files\qBittorrent\qbittorrent.exe
    C:\Program Files\PowerShell\7\System.Management.Automation.dll
    C:\Program Files\qBittorrent\qbittorrent.pdb

| Input | 486 bytes saved | Filtered | Encode ms 420 → 486 | Decode ms 420 → 486 |
|---|---:|---:|---:|---:|
| Node | 241,443 | 9/22 | 196.206 → 194.258 | 66.861 → 72.839 |
| qBittorrent | 662,629 | 6/10 | 86.475 → 84.063 | 28.682 → 32.254 |
| PowerShell | 458,233 | 2/5 | 42.768 → 41.999 | 14.568 → 15.203 |
| PDB | 0 | 0/43 | 278.367 → 278.682 | 105.339 → 106.419 |

466 filtered 22 PDB frames and added 12,540 bytes. The minimum coverage
rule avoided all of those. All three executable inputs shrank with 486
and had lower median encode times, though the small time differences
are sensitive to clock changes. All decoded more slowly. The penalty
on 20 workers may be related to memory traffic. Test combining the
address traversal with checksum updates without changing the stream.


## 1164 | --stripes-full

Use 1162's full procedure and peak tests with 486,487,488,489. Require
all encoded bytes equal 486 for every frame. 487 hashes and copies the
input in 128 KiB stripes, applying the selected 16 KiB filters after
each copy. After Zstd has completely reconstructed the transformed
history, apply the inverse and hash each restored stripe in order.
488 uses 16 KiB stripes. 489 restores into scratch, then copies to its
final location in 128 KiB stripes during the inverse pass. No inverse
is allowed while future matches might still depend on those bytes.

| Medium | 1 encode | 1 decode | 20 encode | 20 decode |
|---|---:|---:|---:|---:|
| 486 | 999.560 | 412.148 | 81.362 | 36.347 |
| 487 | 979.641 | 406.919 | 77.735 | 34.405 |
| 488 | 977.303 | 406.302 | 76.496 | 33.969 |
| 489 | 979.074 | 423.975 | 77.209 | 38.381 |

All outputs match. 488 cut medium 20-worker encode and decode times
by 5.98% and 6.54% relative to 486. 489's extra copy lost time on
decode with both worker counts. Reject it. These comparisons isolate
the implementation cost for the same stream. They do not establish
that filtering itself beats the unfiltered control.


## 1165 | --tiles-compare

Same full procedure with 420,486,488,490. No cross-run speed estimates.
490 applies 488's 16 KiB checksum scheduling to 466, retaining the
original 48-bit matcher and permitting one active tile to trigger the
filter. It is a high-compression control. Compare sizes against 1162,
check the number of filtered frames and record paired wins by trial.
All timings include transform selection and checksums. Only the
research driver can read this family of experimental wrappers.


| Medium | Bytes | 1 encode | 1 decode | 20 encode | 20 decode |
|---|---:|---:|---:|---:|---:|
| 420 | 245,639,380 | 1031.537 | 353.849 | 75.570 | 27.501 |
| 486 | 236,903,369 | 996.647 | 410.272 | 81.522 | 35.738 |
| 488 | 236,903,369 | 970.449 | 404.766 | 75.289 | 33.460 |
| 490 | 226,979,613 | 1102.766 | 415.406 | 85.584 | 34.322 |

488 reduces medium size by 3.56% and single-worker encode time by 5.92%
(4/4 wins). Parallel encode is effectively tied (2/4 wins, -0.37%).
Decode takes 14.39% and 21.67% longer (0/4 wins each). 490 saves 7.60%
but loses all four timed comparisons. Peak process working sets are
within 1 MiB of 420. All 168 full runs, including peak runs, verified.
On all 2.44 GB the 420 → 488 changes are 1,502,054,145 → 1,493,318,134
bytes, 1606.178 / 589.521 → 1542.694 / 641.043 ms at one worker,
147.178 / 87.821 → 146.297 / 94.088 ms at 20. The three other sets
had identical compressed bytes. No update to release 1064. No new
Silesia run. A result on executable-heavy input cannot be extrapolated
to the mixed final corpus.

## Next experiment

Retain 420 for decoder speed, 488 for the binary tradeoff, and 490 for
size. First profile inverse filtering separately from the entropy decode
and verification. Count accepted operands, overlaps and inactive lanes.
Consider a SIMD fast path that handles isolated operands simultaneously
and retains the proven sequential order for overlaps. Verify against the
exact 488 output and compare on both worker counts. Do not inverse-filter
LZ history before its last use. Neither the extra copy in 489 nor the
packed probe in 1158 warrants repeating without a new mechanism.

