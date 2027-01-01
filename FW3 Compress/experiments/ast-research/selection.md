# 1123 onward | Charging for overlapping matches

Use the ordinary build of build-frontier.ps1 and the tool paths in
frontier.md. Timings on NL Desktop (Core Ultra 7 265K) CPU 0, no file
I/O. 16 development blocks per set as in 1092, 4 MiB each, three
rotations, summed per-block median times. Every timed round trip
compares every input byte outside the timing. The automatic paths
include their verification and 10 bytes of wrapper per frame, with
block lengths external as in 1121. These are codec measurements.
Use 232 as control and 234 for the five-byte version (219 encoder,
232 decoder). No new Silesia measurements for tuning. Production 1064
and the frozen controls stay intact.

Run frontier.exe <Baseline> FLAG and save stdout as results/ID.csv,
then run py -B matches.py results/ID.csv. Archives under AST Bench/
research1075 include the actual executable, C++ sources and build command.

## 1123 | --prices

235–242 use six-byte keys for odd modes and five for even. 235/236
inspect at most eight bytes, 237/238 count both matches to the end
when their offsets differ. The estimate is six bits per matched byte
minus bit width of the explicit offset code and one bit per byte of
later start. It approximates the value of the avoided literals. It
does not estimate the full entropy tables. 239/240 allow the recent
distance at probe+2 to compete as well. For that hit the offset charge
is zero. 241/242 instead take the first hit as in the controls and use
the short recent distance code where legal, updating history according
to the presence of literals. 1,440 verified round trips.

| Medium | Bytes | Encode ms | Decode ms |
|---:|---:|---:|---:|
| 232 | 27,680,658 | 111.581 | 38.426 |
| 234 | 27,219,278 | 124.450 | 39.461 |
| 235 | 27,562,547 | 128.799 | 37.990 |
| 236 | 27,020,012 | 141.184 | 39.202 |
| 237 | 27,494,632 | 127.994 | 38.010 |
| 238 | 26,935,954 | 139.558 | 39.049 |
| 239 | 27,393,850 | 144.362 | 38.030 |
| 240 | 26,848,283 | 157.364 | 38.849 |
| 241 | 27,669,824 | 115.706 | 38.602 |
| 242 | 27,205,274 | 124.787 | 39.869 |

Every new mode lost on all 16 medium encode times vs 232. The full
comparison with five-byte keys saved 832,375 bytes but cost 41% more
encode time. The eight-byte cutoff was also slower than the complete
count at both widths. No reason to keep that cutoff.


## 1124 | --ties

Compare the two candidates only on two valid, different distances.
243/244 use the same score as 237/238. Their sizes agree per block.
245/246 retain one suffix byte in the slot and choose right when
only that candidate continues beyond the key. 247/248 also allow
a closer or equal offset that can extend back one byte when neither
continues. 249/250 inspect two overlapping four-byte ranges for the
continuation. 251/252 instead allow the left candidate to displace
a recent-distance hit of length four when sufficiently close. Same
odd/even convention. 1,728 verified round trips.

| Medium | Bytes | Encode ms | Decode ms |
|---:|---:|---:|---:|
| 232 | 27,680,658 | 112.154 | 38.437 |
| 234 | 27,219,278 | 122.879 | 39.576 |
| 243 | 27,494,632 | 120.490 | 38.044 |
| 244 | 26,935,954 | 133.116 | 39.148 |
| 245 | 27,587,499 | 119.386 | 37.982 |
| 246 | 27,073,351 | 130.838 | 39.220 |
| 249 | 27,576,454 | 117.950 | 38.096 |
| 250 | 27,075,438 | 131.159 | 39.467 |

The relative penalty for pricing six-byte hits fell from 14.7% in
1123 to 7.4% in 1124. Still slower on all medium blocks. No promotion.

## 1125 | --widths

Allow the exact index on both text and general routes. Modes 253–256
use five bytes, 257–260 six and 261–264 seven. For each width, index
bits increase from 15 to 18, giving 256 KiB to 2 MiB of index per worker.
For seven bytes and for six with a 15-bit index, the 64-bit slot now
contains 41 low input bits and a 23-bit one-based position. With at
least 15 high product bits and an odd multiplier, equality uniquely
identifies the full key. 2,016 verified round trips.

| Medium | Bytes | Encode ms | Decode ms |
|---:|---:|---:|---:|
| 232 | 27,680,658 | 112.204 | 38.313 |
| 256 | 26,715,055 | 127.734 | 39.327 |
| 260 | 27,028,846 | 115.794 | 38.062 |
| 261 | 30,859,924 | 102.287 | 38.904 |
| 262 | 29,370,927 | 101.783 | 37.883 |
| 263 | 28,455,939 | 103.917 | 37.154 |
| 264 | 27,703,207 | 106.139 | 36.703 |

264 improved medium encode time in all 16 blocks at +22,549 bytes.
On easy, 262 saved 17,130 bytes vs 232 and encoded faster in all
16 blocks (42.154 vs 44.344 ms). Use the existing content classifier
to keep text at 16 index bits and try larger indexes on general blocks.


## 1126 | --fraction

265–276 choose the seven-byte 512 KiB index (262) on the existing text
profile. On general data, 265 keeps 264. 266–272 key the low 49–55
bits of each 56-bit word. The low 41 input bits and high 18 bits of
the truncated odd product still determine the entire selected key.
At least six complete bytes must agree. Extension counts actual bytes
and can stop before the partially matched seventh byte. 273/274 test
4 and 3 MiB indexes with complete seven-byte keys, the latter merging
adjacent slots by multiplying the index by 3/4 and rounding down.
275/276 test full pricing on distinct hits and continuation selection
with the new seven-byte index. 2,016 verified round trips.

| Medium | Bytes | Encode ms | Decode ms |
|---:|---:|---:|---:|
| 232 | 27,680,658 | 111.938 | 38.182 |
| 265 | 27,703,207 | 105.043 | 36.791 |
| 266 | 27,236,293 | 111.974 | 37.871 |
| 267 | 27,358,981 | 109.942 | 37.613 |
| 269 | 27,556,314 | 107.572 | 37.422 |
| 271 | 27,675,527 | 106.531 | 36.975 |
| 273 | 27,432,479 | 119.454 | 36.677 |
| 274 | 27,520,513 | 119.005 | 36.681 |
| 275 | 27,558,945 | 108.613 | 37.195 |

The 3 and 4 MiB indexes were slower to encode on 15/16 medium blocks.
267, 269 and 271 span the 50, 52 and 54-bit tradeoffs. Select those
three for full measurement. The automatic text profile never uses
a filename. Entering the older generation-based experiment 205 from
a differently sized or differently tagged table now clears scratch.
The 205 rollover self-test starts from 261 to exercise this transition.


## 1127 | --fraction-full W

Use the 1121 procedure on all four development sets. Also run --peak W M
on medium in fresh processes for each worker count W and each method M in
the listed order. Commands use affinity 1 and FFFFF. Capture one.csv,
multi.csv and peak.csv as in 1111 and run py -B full.py results/1127.
The classifier maps text to another general Zstd frame (wire ID 175),
so the new output counts fold text into other. Sparse blocks are unchanged.
All 160 set restorations passed, as did eight memory processes.
Time is the sum of per-set medians in milliseconds. MiB figures include
all process buffers, code and runtime.

| Mode | Bytes | 1 enc | 1 dec | 20 enc | 20 dec | 20 peak WS MiB |
|---:|---:|---:|---:|---:|---:|---:|
| 232 | 1,508,939,237 | 1658.906 | 597.449 | 146.662 | 86.829 | 1949.406 |
| 267 | 1,506,091,392 | 1622.248 | 593.508 | 177.027 | 88.154 | 1969.121 |
| 269 | 1,507,966,256 | 1597.008 | 589.417 | 172.051 | 87.523 | 1969.180 |
| 271 | 1,508,986,662 | 1588.858 | 585.613 | 168.775 | 86.523 | 1969.023 |

269 saved 972,981 bytes and cut single-worker encode and decode time
by 3.73% and 1.34% respectively. All three lost badly on parallel encode.
22.297 of the 25.389 ms penalty for 269 came from medium alone. Its
20-worker peak working set increased 19.774 MiB. Test the same key
widths with shorter entries. A link to cache behavior is a hypothesis,
not a conclusion from working set size alone.


## 1128 | --tags W

Keep the 2^18 buckets. Replace each general 64-bit entry with a 22-bit
one-based position and the 10 product bits immediately below the bucket
number. Every insertion requires at least eight remaining bytes in a
4 MiB frame. Reject invalid positions and check the full 50/52/54-bit
key against the source after a tag match. The text route retains its
512 KiB wide table. A mixed workload can retain both buffers on a worker.
Medium peak measurements below exercise general data only.

Repeat 1127's protocol with modes 232,277,278,279. Use results/1128.
At warm-up compare every candidate's packed output to its wide
equivalent (267,269,271) byte for byte outside timing on each data set
and at each worker count. All 3,504 frame comparisons passed. All 160
set round trips and eight peak processes passed. Size equality across
runs is checked in full.py. Process peaks are single observations.

| Mode | Bytes | 1 enc | 1 dec | 20 enc | 20 dec | 20 peak WS MiB |
|---:|---:|---:|---:|---:|---:|---:|
| 232 | 1,508,939,237 | 1656.931 | 598.474 | 146.471 | 85.910 | 1949.543 |
| 277 | 1,506,091,392 | 1595.845 | 591.706 | 144.776 | 86.872 | 1949.754 |
| 278 | 1,507,966,256 | 1573.009 | 593.578 | 143.101 | 87.568 | 1949.164 |
| 279 | 1,508,986,662 | 1561.043 | 586.256 | 142.442 | 86.802 | 1949.297 |

278 reduced encode time vs the concurrent control by 5.06% at one
worker and 2.30% at 20. Its 20-worker decode time rose 1.93%.
The 52-bit pair went from 17.31% slower than control in 1127 to
2.30% faster in 1128. This change also includes the extra key check.
CPU cache events were not measured. Keep 278 as a speed experiment.

## 1129–1130 | Separate files and DLL compatibility

Use -FractionGate for 269 and -FractionGate -Tagged for 278. Build
stream-check.cpp as in match-cost.md. Use the original 232 from 1122.
SHA-256 of adapters used on the laptop, in order 232,269,278

    fe2d772789180a7d1a41e7421684effc00ce2335cfc165bbc011a1d361b74c2c
    3bb19dc05d3d707a1e73de787336d05bf606687de66169ea232f8551454aa6bb
    af8825a1f23fc7d7fcf848a9362d0d5ee639146c237638e18e93f62c2e7d722c

Set H to C:\Program Files (x86)\Windows Kits\10\Include\10.0.26100.0
and D to C:\Program Files\dotnet\sdk\8.0.428. Run

    stream-check.exe --foreign next232.dll next269.dll "%H%" "%D%"
    stream-check.exe --foreign next232.dll next278.dll "%H%" "%D%" next269.dll

Sort matching paths recursively, concatenate the first 64 MiB of each
category, split into 16 independent 4 MiB blocks. The last file may
be partial. This untimed validation measures sizes and compatibility
on local SDK files. It cannot establish speed or predict Silesia.
Both directions of cross-decoding passed, both DLLs rejected changed
checksums on each frame and 278 reproduced 269's exact packed bytes.
See results/1129/foreign.csv and results/1130/tagged.csv.

| Category | Files used | 232 bytes | 269 and 278 bytes | Change |
|---|---:|---:|---:|---:|
| Windows SDK .h | 1,333 | 4,165,627 | 4,183,840 | +0.44% |
| .NET SDK .dll | 294 | 26,392,905 | 26,826,477 | +1.64% |

The smaller output on the development sets did not generalize. Keep
232 as the control and 1064 in production. Do not tune on these two
spent holdouts. Next isolate missed short matches from table conflicts
in development data. Test giving the high-density index a six-byte
key with a compact position tag, and sample alternative short-key
coverage before paying a second probe per position. Keep the held-out
Silesia gate frozen for a complete candidate.

