# 1143–1148 | Match value and entropy block boundaries

All experiments are confined to the research harness. The frozen
comparison uses 4 MiB external frames. The entropy coder can split
one frame into multiple blocks without clearing the match history.
This is distinct from shrinking frames in 1139. Keep the input order,
4 MiB limit, 10-byte frame wrapper, checksum verification and 316
matcher unchanged except where the experiment explicitly edits sequences.
No tuning on Silesia. All sizes include the frame wrapper. As in lzbench,
the caller supplies the outer frame lengths.

## 1143 | Drop selected commands and actually encode again

Use the pinned build-frontier.ps1 toolchain from frontier.md with
-Ablate (the archived build set CL=/DLAB_ABLATE). Run locally with
frontier.exe <Baseline> --ablate and py -B ablate.py results/1143.csv.
This is an untimed size experiment. Use 16 samples per group from the
1134 screen, retaining all 35 indexed frames (16 easy, 16 medium, 3 hard).
13 easy frames use the text index. Keep the exact parser. After parsing
each internal block, replace selected commands with source bytes, compute
the actual distances from the original history, and repair repeat codes
against the changed history. Preserve valid codes except for experiment 14.
Then use the normal entropy coder. Later blocks see the real updated repeat
history. These marginal effects include all such interactions and cannot
be added to one another or interpreted as individual symbol prices.

First instrumentation assumed 32 blocks per frame. The guard stopped it
on the first easy input, which has 48. Count the actual blocks instead and
check each wire header, last flag and total frame size. The final run
verified 35 original frames and 525 rebuilt frames byte for byte on
decode. Test 0 also matched every original packed byte and 1134's sizes.
Original block counts and commands from blocks stored raw or as a single
repeated byte follow.

| Set | Internal blocks | Raw or RLE | Commands | Commands in raw or RLE |
|---|---:|---:|---:|---:|
| Easy | 615 | 0 | 1,659,945 | 0 |
| Medium | 794 | 0 | 3,684,767 | 0 |
| Hard indexed only | 106 | 54 | 29,630 | 409 |

Medium size change vs 27,028,728 bytes. Lengths in bytes. Explicit
means a normally encoded distance. Recent means a repeat code.

| Test | Removed | Count | Size change |
|---:|---|---:|---:|
| 1 | Explicit length 6 | 829,056 | +1,496,552 |
| 2 | Explicit length 7 | 446,571 | +1,194,448 |
| 3 | Explicit length 8 | 281,963 | +999,413 |
| 4 | Explicit length 6 at least 64 KiB back | 261,748 | +357,891 |
| 5 | Explicit up to 7 at least 256 KiB back | 164,996 | +235,556 |
| 6 | Explicit up to 8 at least 1 MiB back | 33,451 | +48,628 |
| 7 | Explicit up to 8 without preceding literals | 459,126 | +1,274,575 |
| 8 | Explicit up to 8 after literals | 1,098,467 | +2,352,123 |
| 9 | Recent length 4 | 132,029 | +235,120 |
| 10 | Recent up to 5 without preceding literals | 26,919 | +63,266 |
| 11 | Recent up to 5 after literals | 287,143 | +588,751 |
| 12 | Explicit at least 1 MiB back | 52,914 | +669,188 |
| 13 | Explicit up to 8 less than 4 KiB back | 607,472 | +1,818,398 |
| 14 | None, prefer the first legal repeat code | 0 | −12,030 |

None of the 13 deletions improved even one of the 35 frames. This does
not rule out waste in individual matches. Rewriting distances in test
14 saved 14,285 bytes across all 35. The additional pass is not justified
by this result given the earlier online pricing costs in 1123.


## 1144 | Native partitioning as controls

Run frontier.exe <Baseline> --partition, no special build flags.
As in 1134, NL Desktop CPU 0, 16 samples each from easy, medium and hard,
three rotations and sums of per-frame median times including routing
and checksums. Each restored frame compared to the original. 1,584 round
trips. Use py -B matches.py results/1144.csv. The 285 control produced
the same sizes as 316. 318 disables the initial split, 319–322 use
increasing Zstd splitter levels 3–6, 323–325 limit the internal block to
32, 64 or 96 KiB. 326 enables additional splitting after matching.

| Medium | Bytes | Encode ms | Decode ms |
|---:|---:|---:|---:|
| 316 | 27,028,728 | 110.470 | 37.585 |
| 318 | 27,184,819 | 108.552 | 36.612 |
| 319 | 26,825,013 | 116.356 | 38.238 |
| 320 | 26,811,987 | 118.790 | 38.157 |
| 321 | 26,802,973 | 124.599 | 38.637 |
| 322 | 26,863,407 | 139.284 | 37.665 |
| 323 | 26,921,651 | 115.943 | 40.285 |
| 324 | 27,017,374 | 110.965 | 38.685 |
| 325 | 27,111,480 | 109.312 | 37.456 |
| 326 | 26,768,780 | 264.427 | 40.060 |

Frequent short blocks cost time and can lose compression. Post-splitting
saved 259,948 bytes but added 139% encode time. This bounds the promise
of these tested policies only. It does not bound other block decisions.

## 1145–1146 | AVX2 boundary detection

Use -Segments. The lab replaces the pre-split object, keeping the stock
function under a private name for controls. No change to dependency files.
The splitter only participates when Zstd requests a decision on a full
128 KiB span. The original first-block and expansion rules still apply.
Use --segments and --bisect respectively. Same 48-frame procedure as
1144. Check both CSV files with matches.py. 1,872 round trips each.

Each slice contributes four 32-byte probes. Count bytes with the high
bit set, zeros, bytes below 32 and bytes equal to their predecessor.
The wider version also counts spaces, decimal digits, zero low nibbles
and bit 6. Compare the packed counters by SIMD sum of absolute differences.
327–329 compare 8 KiB slices to an exponential mean with thresholds
48/72/96. 330–332 use all eight counters with 72/104/136. 333–335 also
require a change in the next slice. 336 uses 16 KiB and four counters.
The latter saved 96,976 bytes on medium for +1.079 ms encode vs 316.
None improved all three metrics on medium.

337–342 instead compare ends, then bisect up to three times if needed.
The ends can hide a different interior. 343–346 score every boundary
with two slices before and two after it. Subtract one quarter of the
within-side variation and penalize cuts below 32 KiB. Keep the strongest
surviving boundary. 343/344 use 16 KiB, 345/346 use 8 KiB. Odd modes
use four counters and threshold 36. Even modes use eight and threshold
56. No sample identities or file types enter this choice.

| 1146 medium | Bytes | Encode ms | Decode ms | Faster encode frames vs 316 |
|---:|---:|---:|---:|---:|
| 316 | 27,028,728 | 110.891 | 37.832 | — |
| 338 | 27,082,034 | 109.214 | 36.953 | 13/16 |
| 343 | 27,027,107 | 109.275 | 37.169 | 14/16 |
| 344 | 27,016,821 | 109.695 | 36.991 | 12/16 |
| 345 | 27,005,724 | 109.532 | 37.122 | 14/16 |
| 346 | 27,002,137 | 110.730 | 37.121 | 8/16 |

Advance 343 for speed, 346 for size, 345 for both. Hard samples
regressed in size on all three. Do not extrapolate to the full corpus.


## 1147 | Full memory comparison

Use -Segments, then frontier.exe <Baseline> --segment-full W for W=1,20
with masks 1,FFFFF. Capture one.csv and multi.csv. Run --peak W M in fresh
processes on medium, in order 316,343,345,346. Check with py -B full.py
results/1147. Each set contains 610,000,000 bytes, 1,000 files and 146
frames. After a warmup, rotate the four methods four times. Sum per-set
medians in ms. Peak working set in MiB includes all driver buffers.

| Mode | Bytes | 1 encode | 1 decode | 20 encode | 20 decode | 20 peak WS |
|---:|---:|---:|---:|---:|---:|---:|
| 316 | 1,502,705,036 | 1635.892 | 599.119 | 147.430 | 87.561 | 1939.070 |
| 343 | 1,502,688,290 | 1609.494 | 592.884 | 146.738 | 87.624 | 1939.527 |
| 345 | 1,502,527,396 | 1615.854 | 595.508 | 146.239 | 87.608 | 1939.180 |
| 346 | 1,502,507,116 | 1621.229 | 597.041 | 146.705 | 87.600 | 1939.031 |

All 160 set trials and eight peak runs verified. 316 matched 1140 sizes.
345 saved 177,640 bytes overall. Easy grew 10,749 bytes. Medium shrank
185,395 and hard shrank 2,994. Random was unchanged. Measured encode times
fell 1.23% and 0.81% respectively. Decode fell 0.60% on one worker and
rose 0.05% on 20 workers. These small differences can include machine
noise. Choose 345 for an independent size and compatibility test because
it had the lowest 20-worker encode time and retained most of 346's saving.

## 1148 | Cross-decode and guarded inputs

Build -Segments -StreamGate -ShortParser 345 and copy short345/fw.dll
to next345.dll. SHA-256
2c47427360f6ed59ae34130503a51b66777147abda9a4d5f5b8ab2b88b1bcc5b.
Use the original next316.dll from 1141. Compile stream-check.cpp with
the 1138 flags and run locally, without timing.

    stream-check.exe --segments next316.dll next345.dll L D E H
    stream-check.exe --split-edges next316.dll next345.dll

Directories in argument order, with sorted regular files by extension,
including only the prefix needed from the last file. This check uses
separate installed paths, with possible shared content between packages.

    C:\Program Files (x86)\Windows Kits\10\Lib\10.0.26100.0\um\x64
    C:\Windows\Microsoft.NET\Framework64\v4.0.30319
    C:\Program Files\Git\usr\bin
    C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Tools\MSVC\14.44.35207\include

| Type | Input MiB | 316 bytes | 345 bytes | Change |
|---|---:|---:|---:|---:|
| SDK .lib | 64 | 10,651,709 | 10,600,333 | −51,376 |
| Framework .dll | 64 | 24,244,166 | 24,252,256 | +8,090 |
| Git .exe | 32 | 14,287,714 | 14,274,852 | −12,862 |
| MSVC .h | 4 | 442,555 | 442,333 | −222 |
| Total | 164 | 49,626,144 | 49,569,774 | −56,370 |

Both readers restored all 41 frames from the opposite writer and rejected
all altered checksums. These samples are now spent. For the separate
72-case edge test, move the original input against the left and right
inaccessible pages in turn. 32 cases changed packed bytes. 144 cross
decodes passed. The new adapter rejected 216 bad requests comprising
truncated input, insufficient output and altered checksum per case.

Keep 345 alongside 316 as research controls. Do not promote to production
or consume another Silesia observation for such a small improvement.
The remaining speed and size gaps call for work inside the parser.
The ablation evidence favors retaining the six-byte hits. A next test
should separate the cost of writing match history from reading it,
and charge for both. Earlier speculative probes and dual slots lost.
Consider densely indexing short literal runs and indexing long copies
only at selected interior positions, with an explicit write budget and
a control that counts the same updates at the existing edge positions.
