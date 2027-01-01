# 1113–1117 | Sparse search, copying and checksums

## Result

Keep 214 for further experiments. Retain production 1064. The complete
development harness measured a 24,324,848-byte saving against 1064.
The reduction in encode time against 1064 disappears if the random
set is excluded. No change to the release or its file format.

## Method

NL Desktop, Core Ultra 7 265K. The same resident 610 MB sets, 4 MiB
boundaries, worker pool and rotation as 1111. Include worker dispatch
and XXH3. Exclude I/O and independent byte comparisons. One warm-up per
mode followed by four timed trials per set. Sum per-set median times.
Compare the full compressed bytes against the initial 195 output per
block for all research candidates and every restored byte against
the original for all modes. 1113–1115 use hard and random only.
1116 uses all four. All 400 set round trips across these runs passed.
Only the flat branch of 195 changes. This does not accelerate its
ordinary six-byte matcher or text parser.

## Counting first

[Inventory](results/1114-inventory.csv) from an offline 195 pass.
The hard set contains 124 sparse blocks of 517,725,312 original bytes,
263,684 references and 503,860,460 literal bytes. Every one contains
at least one reference. Its remaining 22 blocks use 175. All 146 random
blocks are sparse with zero references. Thus an empty-record fast path
alone cannot change hard decode time on this sample.

## 1113 | Merge passes

* 206 adds a 10-bit tag to the existing 22-bit position field. A true
  equal key must also have an equal tag. The original key comparison
  remains mandatory. Table positions stop short of the 4 MiB limit.
* 207 also interleaves raw copying and XXH3 stripes when no references
  are present. 208 adds sparse marker detection to the same pass.
  Check masks in order, skip the original unsearchable tail and abandon
  speculative output on the first repeated eight-byte key. On fallback
  restart with the original tagged parser, including backward extension
  and the original 12-byte acceptance threshold. The speculation can
  restart even if the match later proves too short. No false decision
  to discard an existing reference is allowed.
* Random 1-worker encode ms, 195 / 206 / 207 / 208, respectively
  96.232 / 89.597 / 101.445 / 53.889. Decode 46.818 / 45.819 /
  47.712 / 47.893. With 20 workers 208 improved encode 28.424 to
  25.806 but worsened decode from 24.265 to 25.758. This warranted
  testing alternative stores. These are timed code paths. No claims
  about physical DRAM traffic or instruction counts.

## 1114 | Write combining

Each streaming variant uses a cached prefix, 64-byte aligned AVX2
non-temporal stores, a cached tail and a store fence on exit including
restart. 209 issues stores while hashing each stripe. 210 prefetches
and streams after each 1 KiB group. 211 prefetches and uses ordinary
stores. All use the pinned xxHash long-input finalization, including
the special overlapping last stripe. The short path delegates to xxHash.

| Random 610 MB | Encode 1 ms | Decode 1 ms | Encode 20 ms | Decode 20 ms |
|---|---:|---:|---:|---:|
| 195 | 97.196 | 46.030 | 28.318 | 23.967 |
| 209 | 86.596 | 61.991 | 16.500 | 16.495 |
| 210 | 87.985 | 23.755 | 16.510 | 16.420 |
| 211 | 51.953 | 47.733 | 25.519 | 25.812 |

## 1115 | Mixed blocks

212 uses 211 on encode with one worker and 210 with multiple workers.
Raw decode uses 210. Only 1 and 20 workers were measured. 213 fuses
the digest with complete 1 KiB segments inside literal gaps. Hash
cross-boundary segments from the original or reconstructed prefix.
Retain the last stripe for normal finalization. 214 additionally uses
streaming stores for at least 16 KiB literal gaps on encode only.
Decode continues to use cached stores for mixed blocks because later
references can immediately read from them. No user-facing switches.

Hard, 195 to 214, encode / decode ms 147.287 / 70.461 to
115.669 / 50.945 with one worker. At 20 workers 30.158 / 26.663 to
24.319 / 25.548. All four paired trials improved for each operation.
Random also won all four pairs in both directions at each worker count.

## 1116 | Complete development run

| Mode | Bytes | 1 encode ms | 1 decode ms | 20 encode ms | 20 decode ms |
|---|---:|---:|---:|---:|---:|
| 1064 | 1,533,264,085 | 1,691.763 | 692.696 | 149.285 | 95.111 |
| 195 | 1,508,939,237 | 1,736.090 | 667.483 | 164.993 | 104.741 |
| 213 | 1,508,939,237 | 1,674.489 | 626.527 | 151.408 | 97.012 |
| 214 | 1,508,939,237 | 1,665.493 | 626.215 | 147.881 | 95.944 |

Against 195, random accounts for 43.928 of 70.597 ms saved on encode
at one worker and 11.100 of 17.112 ms at 20 workers. Without random,
214 vs 1064 takes 1,613.720 vs 1,590.193 ms to encode with one
worker and 131.081 vs 129.527 ms with 20. The roughly 1% differences
at 20 workers on the full sets need replication before drawing a ranking.

Independent Windows process peaks on hard, including common input,
output and packed buffers, without the reference comparison buffer.
One additional verified round trip per cell, eight total.

| Mode | 1 working set / commit MiB | 20 working set / commit MiB |
|---|---:|---:|
| 1064 | 1,834.39 / 1,833.07 | 1,955.45 / 1,967.84 |
| 195 | 1,832.96 / 1,833.43 | 1,939.08 / 1,983.51 |
| 213 | 1,832.96 / 1,833.43 | 1,942.55 / 1,987.45 |
| 214 | 1,832.98 / 1,833.45 | 1,942.36 / 1,987.42 |

## 1117 | Silesia decision

Use the frozen lzbench and input in README. Verified SHA-256 on the
desktop for both and for the new DLL
b8f969d4ed8516465d04d2951f8506879c4c51f417a3e1522d47d3e339a09c83.
The harness still labels the DLL 948. The adapter counts active work
contexts, since lzbench creates one per external worker before timing.
No competitor was rerun. Both runs exited successfully with empty
stderr. Single run per worker count, unrounded sizes.

| Workers | Bytes | Encode MB/s | Decode MB/s |
|---|---:|---:|---:|
| 1 | 69,865,888 | 635.40 | 2,059.19 |
| 20 | 69,865,888 | 7,321.84 | 20,675.59 |

214 reduced size by 1,049,232 bytes from 151 but remained 4,429,583
above level 4 and 1,504,005 above 1064. Both speed thresholds still
fail at both worker counts. No promotion. Next examine the *non-flat*
paths on independent development inputs. Specifically, break down
medium's 85.206 ms one-worker encode deficit to 1064 by parser,
entropy coding and checksum time. Avoid treating high-entropy wins
as a proxy for the general case.

## Reproduction

Use build-frontier.ps1 and the tool paths in frontier.md. Without
switches run frontier.exe with Baseline, then --flat / --stores /
--gaps / --fused for 1113 through 1116, then worker count 1 or 20
with affinity 1 or FFFFF. Redirect to one.csv and multi.csv respectively.
For inventory use --inventory and omit the worker count. Capture
1116 peak.csv as in 1111 using --peak-hard and modes 0,195,213,214.
Use py -B flat.py results/1113 through 1115 and py -B full.py results/1116.
The first inventory build warned about an extra printf specifier. It
was corrected and rebuilt before any inventory output was collected.

Use -FusedGate for fused/fw.dll. For 1117 place it beside the pinned
lzbench.exe and use the README flags with -efw3 -b4096. See raw CSVs
in results/1117. Archived builds and checks are in AST Bench/research1075.

Build flat-check.cpp with MSVC x64 /std:c++20 /O2 /MD /EHsc
/fsanitize=address /DNOMINMAX and the xxHash include path. Repeat
with /arch:AVX2. Each build passed 6,144 differential checks with
1,024 input cases and 9,068 reference records. Both compare exact
encoded bytes against 139 plus the 195 envelope. AddressSanitizer
reported no errors. Builds without debug symbols gave symbolization
warnings. The regular frontier self-test also covers misalignment,
edge sizes, tampering, ordinary frame decoding and generation rollover.
