# 1131 onward | Short matches and index collisions

Use the same x64 toolchain and 4 MiB development blocks as selection.md.
The production code and the fixed Silesia inputs are untouched. The 232
control and new candidates use the same verified decoder and include
the ten-byte wrapper and the Zstd frame or sparse payload. Block sizes
are supplied by the memory harness. Code and executable archives under
AST Bench/research1075. 1131 and 1132 use the same executable.

## 1131 | Fixed probe replay

Run frontier.exe <Baseline> --replay locally. Save as results/1131.csv.
Only the 22 blocks classified as general data enter this diagnostic
(3 easy, 16 medium, 3 hard, see CSV for membership). 280 records the
exact insertion order, pair decisions and repeat priority of parser 278.
Each trace must reproduce 278's packed bytes and the entire input on
restore. The tracing specialization is never used in a speed trial.

For each key width replay both probes before either write. Insert both
positions even for a recent-distance match. Include backfills in order.
For each pair missed by 278, count opportunities in a collision-free
set of all previously inserted keys, a direct table with 2^18 buckets,
two distinct full keys per 2^17 buckets and a direct 2^19 table.
The exact set uses linear probing and full keys. An opportunity means
at least one of the two positions matches. Lost means an original
non-repeat hit that would be missed by the new direct table. At 52
bits every original non-repeat decision must agree. Run py -B replay.py
results to validate counts and cross-check all 22 sizes against 1132.

Medium totals over 9,889,533 missed pairs, 1,905,586 ordinary hits
and 1,221,211 recent-distance hits.

| Bits | Possible | Direct | Two ways | Larger | Lost |
|---:|---:|---:|---:|---:|---:|
| 52 | 491,428 | 0 | 97,455 | 170,237 | 0 |
| 48 | 1,144,738 | 650,175 | 682,094 | 813,633 | 100,638 |
| 44 | 1,496,183 | 932,799 | 979,773 | 1,126,459 | 90,269 |
| 40 | 2,627,360 | 1,955,825 | 2,039,943 | 2,206,575 | 64,110 |

The 491,428 opportunities at 52 bits are losses from overwrites.
Reducing to 48 adds 653,310 possible hits with unlimited retention.
A different parse changes future probes. The counts give neither a
byte bound nor a predicted speedup.

## 1132 | --short-keys

For the timing screens use NL Desktop CPU 0, one worker, 48 blocks of
4 MiB in memory, three rotated trials, sum of per-block medians. Save
stdout as results/ID.csv then run py -B matches.py results/ID.csv.
Each restoration is compared to every original byte. 2,016 verified
round trips for 1132. Keep 278's 18-bit bucket, 10-bit fingerprint,
22-bit position, source verification and text parser. Change the
number of bits from the input word that enter the odd product and
the final equality test. Use the same prime at every width.

| Medium | Bits | Bytes | Encode ms | Decode ms |
|---:|---:|---:|---:|---:|
| 232 | separate control | 27,680,658 | 112.988 | 38.183 |
| 281 | 40 | 26,714,475 | 122.708 | 39.232 |
| 283 | 44 | 27,063,682 | 113.753 | 38.224 |
| 285 | 48 | 27,028,728 | 110.417 | 38.008 |
| 277 | 50 | 27,358,981 | 108.002 | 37.719 |
| 278 | 52 | 27,556,314 | 105.764 | 37.454 |
| 290 | 56 | 27,703,207 | 103.616 | 36.693 |

48 bits dominates 44 bits here despite fewer potential hits.
Keep 285 as a candidate and 278 as the faster comparison.


## 1133 | --pairs

2,160 verified round trips. In 291–294 keep two entries in each bucket.
Retain the most recent position for each of the last two distinct
fingerprints, choosing one and checking the complete key. Unlike the
replay's full-key history, equal fingerprints can still cause collisions.
295/296 skip both initial writes when a recent distance matches.
297/298 also skip backfills in that case. 299/300 combine the two
fingerprint differences in an early rejection branch. 301/302 add
backfill suppression on recent-distance hits.

| Medium | Bytes | Encode ms | Decode ms |
|---:|---:|---:|---:|
| 232 | 27,680,658 | 112.674 | 38.862 |
| 285 | 27,028,728 | 110.402 | 38.180 |
| 291, 48 bits, 1 MiB | 27,125,561 | 131.873 | 38.355 |
| 292, 48 bits, 2 MiB | 26,774,385 | 136.914 | 38.263 |
| 293, 40 bits, 1 MiB | 26,761,135 | 142.383 | 39.526 |
| 295 | 27,063,273 | 110.924 | 38.554 |
| 297 | 27,156,992 | 110.267 | 38.113 |
| 299 | 27,028,728 | 119.762 | 38.110 |

Retaining more history did not improve the tradeoff. The extra hits
from the offline estimate can be offset by lost hits, overlap and
different future probes. Reject both dual slots and write suppression.

## 1134 | --reuseword

1,872 verified round trips. 303–308 additionally reproduced every
compressed byte of 285. 303 carries the XOR of the source and target
word from verification into length counting. A nonzero XOR gives the
first mismatch directly. 304 extends this to the recent-distance check.
305–308 take ten fingerprint bits directly from the key at offsets
0,38,16,24. 309 changes the multiplier. 310 folds six bytes into 32
bits first. 311/312 rescale a 19-bit hash into 1.25 and 1.5 MiB.

| Medium | Bytes | Encode ms | Decode ms |
|---:|---:|---:|---:|
| 232 | 27,680,658 | 112.699 | 38.227 |
| 285 | 27,028,728 | 110.086 | 37.673 |
| 303 | 27,028,728 | 112.761 | 37.856 |
| 304 | 27,028,728 | 113.716 | 37.797 |
| 309 | 27,028,846 | 110.063 | 37.675 |
| 310 | 27,051,730 | 129.078 | 37.724 |
| 311 | 26,933,953 | 114.219 | 37.693 |
| 312 | 26,870,782 | 114.537 | 37.597 |

The explicit XOR reuse added work to the hot path and lost on encode
time. All four input fingerprints were slower. Keep 285. The three
easy blocks on the general route gave larger output at 48 than 52 bits
while all 16 medium blocks improved. Test using the first block's
literal and command counts as a signal for long runs.


## 1135 | --short-full W

Follow the 1127 protocol. Use W=1 and 20 with affinity 1 and FFFFF.
For medium peak processes use --peak W M with M=232,285,313,314 in
that order. Run py -B full.py results/1135. All 160 full-set round
trips and eight fresh-process memory measurements verified. Four
timed rotations after one warmup, sum of per-set medians. Times in ms
and peak process working set in MiB including the harness buffers.

285 uses a direct 48-bit key in the 1 MiB tagged index for general
data and 262 for text. 313 preserves 232's stock text path. 314 starts
as 313. It switches the general path to seven bytes for the remaining
frame when the first block has less than 1/8 literals and an average
match longer than 16. There is no extra input scan. Previous slots
are never trusted without checking the new key against source bytes.

| Mode | Bytes | 1 enc | 1 dec | 20 enc | 20 dec | 20 peak WS |
|---:|---:|---:|---:|---:|---:|---:|
| 232 | 1,508,939,237 | 1659.108 | 608.812 | 145.589 | 87.130 | 1949.531 |
| 285 | 1,502,705,036 | 1620.959 | 607.184 | 147.184 | 87.786 | 1949.230 |
| 313 | 1,502,694,914 | 1637.076 | 607.873 | 148.027 | 87.601 | 1949.270 |
| 314 | 1,502,758,877 | 1633.324 | 605.513 | 147.624 | 87.837 | 1949.250 |

285 saved 6,234,201 bytes overall. Medium alone saved 6,227,048.
Easy grew 26,256 bytes, hard shrank 33,409 and random was unchanged.
285 encoded 2.30% sooner with one worker but added 1.10% to the
20-worker time and 0.75% to parallel decode. The first-block signal
slightly helped easy vs 313 but gave back 89,557 bytes on medium.
Choose 285 for further validation, keeping the same automatic rules
on both thread counts. No production promotion.

## 1136 | Independent adapter check

Build build-frontier.ps1 with -StreamGate -ShortParser 285.
Use the 232 DLL from 1122 and build stream-check.cpp as in match-cost.md.
Run stream-check.exe --libraries next232.dll next285.dll L D H locally.
The directories L, D and H are, in order,

    C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Tools\MSVC\14.44.35207\lib\x64
    C:\Program Files\dotnet\shared
    C:\Program Files\Git\mingw64\share

Use sorted regular files by extension. Cut the concatenation at 64 MiB
each for libraries and DLLs, 8 MiB for HTML, split into 4 MiB frames.
The last file may be partial. These separate inputs have different
paths from 1129–1130. No guarantee of disjoint internal code or text
among installed packages. All 34 frames cross-decoded both ways and
both adapters rejected the modified checksums. This is untimed.
See results/1136/libraries.csv. No timing inference from this check.

| Category | Files contributing | 232 bytes | 285 bytes |
|---|---:|---:|---:|
| MSVC .lib | 9 | 13,007,275 | 12,821,329 |
| .NET runtime .dll | 307 | 28,505,550 | 28,185,549 |
| Git HTML | 168 | 825,552 | 808,309 |

Total saving 523,190 bytes (1.24%). These samples are now spent.

## 1137 | Silesia decision

Use the frozen README recipe. Hashes for the input, lzbench and the
DLL were checked before running on NL Desktop. The DLL SHA-256 was
abd126a5a3f63b5fb039acfa764e767d70a5c7de810216f71019e717c94e05d2.
Use the same binary as 1136 renamed to fw.dll next to lzbench.exe.
One run per worker count, only -efw3. The printed name is fixed to
948 in the harness. Results/1137 contains the original CSVs. Both
commands returned success, with empty stderr and the harness's full
byte comparison. No competitor was remeasured.

| Workers | Bytes | Encode MB/s | Decode MB/s |
|---:|---:|---:|---:|
| 1 | 68,810,232 | 633.39 | 2,116.40 |
| 20 | 68,810,232 | 6,940.77 | 22,755.07 |

285 gained 1,055,656 bytes over 214 and closed 23.83% of its gap to
level 4. It gave up parallel encode throughput vs 214. It measured
faster on all four speeds than frozen 1064 but was 448,349 bytes larger.
Single observations on separate occasions cannot establish a repeatable
advantage. No gate passed. Need to save at least 3,373,928 bytes and
raise throughput by more than 13.42%/7.13% at one worker and about
38.61%/9.25% at 20, subject to rounding. Keep 1064 in production.

Next separate parallel scaling from the amount of work per block.
Measure worker completion spread on independent development data,
test a fixed queue vs work estimates and quantify memory pressure at
intermediate worker counts. Preserve the actual codec bytes for this
comparison. Do not tune against the Silesia input or the spent samples.

