# Experiments 1090–1098

## Decision

Retain 1064. The new matcher and sparse format are lab-only. 149 was the
only new mixed configuration in 1095 that improved the combined size and
all four times against 1064. It lacks an integrity check. With the check,
151 still improved size and both single-worker times on the development
sets, but lost at 20 workers. On Silesia it lost on size and both decode
speeds vs 1064. No Silesia statistics were used to select the profiles.

## 1090–1091 | Locate the missing bytes

Use the same four fixed sets and boundaries as 1088. These local runs
only analyze sizes and match positions. In 1090, parse every verified
frame, separating raw and coded literal lengths, match bytes, command
bytes and framing. For AST count external references as matches and
their 9-byte descriptors as commands. Filtered AST frames refer to
their transformed representation. No opaque frames occurred. All 12
control totals exactly matched the desktop 1088 results. Mode 80 uses
79's profile chosen once for a 4 MiB block but starts a fresh frame
every 1 MiB. Changing boundaries also changes resets, block edges and
headers. It is not a pure measurement of offsets over 1 MiB.

* Hard, 79 vs 1064. Additional net match savings 10,125,719 bytes.
  Literal savings fell by 78,492 and metadata shrank by 265. Net gain
  10,047,492. Resetting 79 every MiB gave back 3,200,538 of that.
* Medium, Zstd 4 vs 79. Match coverage increased by 109,664,699 bytes
  while commands grew by 47,004,821. Literal savings fell by 26,475,392
  and metadata grew by 38,058. Net advantage 36,146,428.

1091 used a separate instrumented decoder generated from the pinned
source in scratch. For each command verify the original referenced
bytes, mark output positions, then count the overlap between modes 79
and 4. The counters agree with the independent frame reader. The
histogram groups newly covered bytes by the full length of the Zstd 4
match, not by the length of the uncovered portion. Only mode 4 rows
carry the missing-byte counters. No instrumentation in timing builds.

| Set | Bytes copied only by 4 | Only by 79 | Of the first column in 5–6 byte matches |
|---|---:|---:|---:|
| Easy | 10,087,257 | 773,354 | 67.31% |
| Medium | 114,602,560 | 4,937,861 | 64.09% |
| Hard | 5,909,243 | 429,569 | 32.96% |

## 1092–1094 | Independent probes

NL Desktop, CPU 0, same 16 blocks per tested set as the first three
classes in frontier.md. Three rotating rounds and full byte verification.
1092 and 1093 use easy, medium and hard. 1094 uses hard and random.

* 81–89 are two probes per step in one 2^16-entry budget. Test 7/5, 5/7,
  6/5, 5/5, 7/5 without backfill, 7/5 with stride 4 or 2, 6/6 and 7/7.
  Default stride 3. Equal keys share the table. Distinct keys split it.
  90–98 repeat at 2^17. 99–110 are stock fast, hash log 16 then 17,
  target length 2 then 3, minimum match 5 to 7. All permit Huffman.
  Medium mode 81 was 30,977,703 bytes at 108.399 ms vs mode 89 at
  29,738,587 and 98.290 ms. Splitting by phase did not pay off. Lost
  phase alignment and reduced bank capacity are plausible causes.
  The test did not separate these two effects.
* 111–124 keep five full bytes and mask the next two according to
  weave.hpp. 125–138 repeat at 2^17. Some tradeoffs between 5/5 and
  7/7 were possible. No decisive combined gain. The early compile
  failure instantiated an invalid mask for regular keys. Fixed with
  a separate compile-time branch before measuring.
* 139–147 use a new sparse format. Select positions by low bits of the
  current byte, hash the next eight bytes, check equality and extend
  both ways. Store a 24-bit count and three 24-bit fields per reference
  (literal gap, length, absolute source). The suffix follows verbatim.
  The external block length is supplied by the harness as before.
  Masks 255,127,63,31, then tagged variants 127,63,31. 146 doubles the
  63-mask table and 147 requires a 32-byte match. On hard 139 used
  65,926,783 bytes, 7.283 and 2.785 ms vs 1064 at 66,582,650 bytes,
  12.113 and 5.338 ms. It gave up 546,135 bytes vs 79. On random even
  the cheapest search costs more than a straight memory copy.

## 1095–1098 | Automatic candidates

Reuse 79's input-only classifier. Use 139 for flat regions and 77 for
printable text. For the remaining data choose 98 in 148 or 88 in 149.
No user-facing choice. As in 1088, 4 MiB blocks, resident inputs, same
clock boundaries and worker pool, one warmup and four rotated trials.
Sum per-class median times in ms. Workers 1 and 20 produced identical
sizes. Output verification is outside the timer. Peak memory is not
isolated in the shared process. Main additional tables for 149 are
64 KiB for sparse references and up to 256 KiB for the 6-byte key.
These are not a measurement of total memory.

| Run | Method | Bytes | 1 enc | 1 dec | 20 enc | 20 dec |
|---|---|---:|---:|---:|---:|---:|
|1095|1064|1,533,264,085|1688.407|690.115|148.291|96.635|
|1095|79|1,529,597,353|1617.011|594.572|141.373|85.991|
|1095|148|1,520,174,564|1615.981|566.060|149.685|82.630|
|1095|149|1,523,561,840|1596.226|583.852|142.925|83.382|
|1096|1064|1,533,264,085|1687.082|691.631|147.425|96.186|
|1096|79|1,529,597,353|1627.692|592.270|140.701|85.569|
|1096|149|1,523,561,840|1599.132|581.808|142.372|82.248|
|1096|151|1,523,567,096|1665.202|666.880|157.653|105.286|

151 wraps 149 in one ID byte plus little-endian XXH3-64 of the restored
bytes. This checks content, not every bit of the encoded representation.
It does not duplicate AST's per-frame and record protection. Tests check
truncations and invalid sparse descriptors, repeated patterns including
overlaps, cross-decoding, digest and payload corruption. The benchmark
adapters are for trusted inputs only.

1097 ran only 151 against the frozen Silesia gate on the desktop. Verified
input and lzbench hashes. The DLL SHA-256 was
9bbac011edd6d3099095eb149e25757ff6913c79e8ee8a8686b4217c1c7d277a.
Both outputs were 70,915,120 bytes. 655.62 / 2,039.42 MB/s at one worker
and 7,702.87 / 19,362.30 at 20 workers. All six comparisons missed.
The optimized lzbench harness labels the slot 948 regardless of DLL.
This was one run per worker count, not an estimate of variance.

1098 kept exactly the same 151 representation. 152 updates XXH3 on
16 KiB chunks during sparse literal copies, 153 uses 128 KiB. Include
any intervening copied matches before finalization. Hard and random
only, 1.22 GB. At 20 workers 151 / 152 / 153 decoded in 50.871 /
42.514 / 43.157 ms, vs 45.311 for 1064. Encode was 57.252 / 54.158 /
53.354 vs 45.110. Single-worker random decode regressed from 46.085
to 54.410 / 53.455 ms. Keep both as experiments. Next measure a
single scan that copies and hashes while finding landmarks on long
literal runs. Avoid assuming a global win from the two-set result.

## Reproduction

Use build-frontier.ps1 as in frontier.md with the project's original
engine_xxhash-src checkout. trace.ps1 takes the same four paths. The
trace source is generated in scratch. -SealedGate builds sealed/fw.dll
for the frozen harness. The original measured binaries are archived
under AST Bench/research1075. No changes to the installed app.

    frontier.exe
    frontier.exe <Baseline> --coverage > 1090.csv
    trace.exe <Baseline> > 1091.csv
    frontier.exe <Baseline> --weave > 1092.csv
    frontier.exe <Baseline> --project > 1093.csv
    frontier.exe <Baseline> --sparse > 1094.csv
    frontier.exe <Baseline> --mix 1
    frontier.exe <Baseline> --sealed 1
    frontier.exe <Baseline> --pace 1

Use the same affinity and file naming as 1088 for the last three
commands and repeat at 20 workers. From the source directory use
`py -B account.py results/1090.csv`, `py -B missed.py results/1091.csv`,
bound.py on 1092–1094 and full.py on results/1095, 1096 and 1098.
