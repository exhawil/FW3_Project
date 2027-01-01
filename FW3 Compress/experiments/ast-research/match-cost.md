# 1118 onward | Time spent on finding matches

NL Desktop, Core Ultra 7 265K. Use the x64 toolchain and object inputs
from frontier.md. Source and binaries archived under AST Bench/research1075.
214 is the checked control from 1116. These are memory codec experiments
with externally supplied lengths. Every encode includes routing, a wrapper,
profile and integrity information. Verify the full restored buffer each
time. No production edits or Silesia tuning.

## 1118 | Attribution

Build with build-frontier.ps1 -Phase in a fresh shell. This replaces one
object using a temporary copy of zstd_compress.c and leaves the vendor
tree untouched. Use frontier.exe <Baseline> --phase W for W=1,20 with
affinity 1,FFFFF. Save stdout in results/1118/{one,multi}.csv. Run
py -B phase.py results/1118. All 20 set round trips matched, including
warm-up. All sizes matched 1116. Four timed trials after one warm-up.
Report medians of worker time fractions. Overlapping workers are summed
before division. Worker wall times include preemption. The two entropy
subcolumns are already part of entropy. Hash out uses decode as denominator.

| Workers | Set | Build sequences | Entropy | Literals | Sequence bits | Clear index | Hash in | Hash out |
|---:|---|---:|---:|---:|---:|---:|---:|---:|
| 1 | Easy | 72.08% | 22.66% | 3.88% | 9.59% | 0.20% | 3.88% | 12.14% |
| 1 | Medium | 72.51% | 24.79% | 10.24% | 8.29% | 0.29% | 1.70% | 5.61% |
| 20 | Easy | 71.66% | 19.55% | 3.28% | 8.80% | 0.50% | 7.09% | 30.82% |
| 20 | Medium | 73.81% | 22.57% | 8.87% | 8.17% | 0.38% | 2.55% | 17.36% |

The sequence stage includes forming sequences and copying literals.
Medium exclusively used the general route. Easy mixed two parsers.
Timing instrumentation affects these measurements. Use fresh ordinary
builds for comparisons below.

## 1119 | Match extension and five-byte indexing

Use --matches on CPU 0, save results/1119.csv and run py -B matches.py
results/1119.csv. 48 development blocks as in 1092, three rotated trials.
Numbers are sums of per-block medians. All 1,296 round trips matched.
215–218 also matched every encoded byte of the control.

| Mode | Change | Medium bytes | Encode ms | Decode ms |
|---:|---|---:|---:|---:|
| 214 | Control | 27,680,658 | 111.721 | 39.083 |
| 215 | Reverse eight bytes at a time | 27,680,658 | 114.652 | 39.041 |
| 216 | No literal copy for chained repeats | 27,680,658 | 112.660 | 39.310 |
| 217 | Also specialize short literal runs | 27,680,658 | 111.067 | 38.894 |
| 218 | Avoid recounting backward extension | 27,680,658 | 111.274 | 39.229 |
| 219 | Exact five-byte slot | 27,219,278 | 122.914 | 40.450 |
| 220 | Require sixth byte from source | 27,694,484 | 135.372 | 38.934 |
| 221 | Increase skip after 64 literals | 27,223,788 | 122.320 | 40.227 |
| 222 | Require sixth byte beyond 64 KiB | 27,242,460 | 129.067 | 40.451 |

217 and 218 show less than 1% change. 219 saved 461,380 bytes on
medium but lost time on all 16 blocks. On easy 219 added 28,394 bytes.
Neither extra sixth-byte check paid for itself. Next test whether
retaining both neighbors can avoid fetching the original five-byte
match to discover its length. Separately reduce insertion density.


## 1120 | Keep neighbors or skip insertions

--edges, results/1120.csv, same validation command with the new path.
1,440 round trips. 223 also reproduced 219's compressed bytes in every
case. A 24-bit tag plus a 17-bit slot uniquely identify the five-byte
word. After the low 24 bits match, multiplication by an odd constant
permutes the remaining 16 bits modulo 2^40. The two neighbors and a
24-bit one-based position fit in the remaining 40 bits. Different
neighbors on both sides prove an exact length of five. When the
previous byte is absent, extension is impossible there anyway.

| Mode | Change | Medium bytes | Encode ms | Decode ms |
|---:|---|---:|---:|---:|
| 214 | Control | 27,680,658 | 111.971 | 39.029 |
| 219 | Five bytes | 27,219,278 | 123.931 | 40.254 |
| 223 | Store neighbors | 27,219,278 | 134.313 | 40.364 |
| 224 | Neighbors, omit probe+2 | 27,330,531 | 132.758 | 40.070 |
| 225 | Omit probe+2 | 27,330,531 | 122.075 | 39.998 |
| 226 | Stride three | 27,716,974 | 116.571 | 40.342 |
| 227 | Stride three, omit probe+2 | 27,853,766 | 115.463 | 40.017 |
| 228 | Omit end−2 | 27,304,264 | 121.308 | 40.352 |
| 229 | Six bytes, omit probe+2 | 27,765,872 | 111.615 | 38.858 |
| 230 | Six bytes, omit end−2 | 27,718,231 | 110.520 | 38.939 |

Neighbor packing slowed both paired comparisons by over 10 ms.
It adds work for every insertion and saves a fetch only for an exact
five-byte match. No counters were collected to isolate the reason.
The best time here (230) gives back 37,573 bytes for 1.3% on medium.
Keep the existing encoder. Investigate the large parallel checksum
share in 1118 on the decode side.


## 1121 | Verify while restored bytes are still recent

All candidates use 214's encoder and keep its method 139 decoder.
For profiles 77 and 175, 231 uses ZSTD_decompressContinue into the
caller buffer and computes XXH3 once at the end. 232 and 233 update
the same digest after at least 128 KiB and 512 KiB of output respectively,
then include any tail. No extra staging buffer. Require exact compressed
input consumption, exact output length and the original XXH3. Self-test
rejects a trailing byte, truncation, short destination and bad checksum.

Run --streams W with the same affinities as 1118 and ordinary build.
Use py -B full.py results/1121. Four sets of 610,000,000 bytes, 1,000
files per set. Rotated order, one warm-up plus four timed runs. All
160 set round trips passed. Each encoded frame was compared byte for
byte with the control outside timing. Sizes also match 1116. Each
mode produced 1,508,939,237 bytes including block wrappers. As before
file boundaries and external lengths are supplied by the benchmark.

| Mode | 1 encode ms | 1 decode ms | 20 encode ms | 20 decode ms |
|---:|---:|---:|---:|---:|
| 214 | 1656.354 | 623.837 | 146.702 | 95.993 |
| 231 | 1656.528 | 629.387 | 147.317 | 96.728 |
| 232 | 1655.293 | 598.281 | 146.414 | 86.906 |
| 233 | 1651.580 | 596.592 | 147.213 | 87.366 |

Sums of set medians. With 232, decode time fell 4.10% and 9.47%.
On easy and medium every timed 232 decode beat every 214 decode for
each worker count. At 20 workers these sets fell from 24.027 to 19.484
and 30.497 to 26.495 ms. On random, where the path is unchanged,
time rose from 16.390 to 16.609 ms. 231 alone was slower. The gain
is consistent with checking output sooner. No hardware counters.
Choose 232 for the next experiments. Both intervals are close. Keep
a single fixed interval and avoid deriving a policy from timing noise.
The encoder is identical, so its small timing differences are noise.

## 1122 | Adapter compatibility and process peaks

Build with -StreamGate and use stream/fw.dll as next232.dll. Use
1117's archived DLL as old214.dll. SHA-256 respectively
fe2d772789180a7d1a41e7421684effc00ce2335cfc165bbc011a1d361b74c2c and
b8f969d4ed8516465d04d2951f8506879c4c51f417a3e1522d47d3e339a09c83.
Use MSVC x64 /O2 /MD /EHsc /std:c++20 /DNOMINMAX for stream-check.cpp
with the original codecs.h directory in the include path.

    stream-check.exe old214.dll next232.dll "%ProgramFiles%\dotnet\packs"
    stream-check.exe old214.dll 214 W "<Baseline>\02-medium"
    stream-check.exe next232.dll 232 W "<Baseline>\02-medium"

First command on the laptop, untimed. Sorted regular .xml and .dll
files in that tree, cut at 4 MiB with file boundaries preserved.
911 files, 918 frames, 105,620,764 input and 20,388,645 packed bytes.
11 small, 284 text, 623 general, no sparse frames. Identical encodes,
both cross-decodes matched the input and all 918 changed checksums
were rejected by 232. File availability depends on the SDK installation.
This is a separate compatibility sample, not an independent timing test.

Last two commands on NL Desktop in fresh processes, W=1 then 20,
same affinities. Each process round-tripped medium once, verifying
every byte, with 252,051,823 compressed bytes. These peaks include
input, reserved packed space, restored data, code and worker storage.
Use within-pair differences only. Single observations cannot establish
the size of a small allocation change.

| Workers | Mode | Peak working set MiB | Peak commit MiB |
|---:|---:|---:|---:|
| 1 | 214 | 1828.375 | 1826.984 |
| 1 | 232 | 1828.387 | 1826.988 |
| 20 | 214 | 1864.863 | 1867.605 |
| 20 | 232 | 1865.199 | 1867.617 |

Raw cross.csv and peak.csv are under results/1122. Keep 1064 in
production. No new Silesia run. The encoder cannot close the 1117
size deficit by changing verification order. The next encoder needs
to improve the value of individual matches. Test selecting among
overlapping hits using their predicted literal and distance costs
before committing a match. Keep 232 as a checked control and compare
against 219 on independent development blocks before full trials.

