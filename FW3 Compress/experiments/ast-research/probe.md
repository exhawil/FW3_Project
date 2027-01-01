# 1104–1107 | Short match visibility before parsing

## 1104 | Instrumented accounting

Use 1091's three complete 610,000,000-byte inputs and 4 MiB boundaries.
Record every hash write and every actual table candidate comparison
in the stock no-dictionary fast loop used by the automatic research
control 79. A repcode can take priority over both table candidates.
All accounting is offline. No hooks enter the speed measurements.

Trace the decoded positional coverage of 79, then decode level 4 and
inspect each 5–6 byte match it copies that 79 leaves partly or wholly
uncovered. Both outputs must equal the input. The totals for missed
bytes and whole matches agree exactly with the separate 1091 trace
by set and by length. Counts below exclude partial matches.

| Set | Whole matches missed | Start probed | Both starts visited | Any aligned pair visited | Different slots at best aligned pair |
|---|---:|---:|---:|---:|---:|
| Easy | 838,363 | 96.09% | 77.26% | 91.63% | 768,161 |
| Medium | 12,330,272 | 68.34% | 44.94% | 78.05% | 9,624,276 |
| Hard | 344,230 | 45.76% | 27.47% | 48.13% | 165,522 |

An aligned pair is a source insertion and a target comparison at
the same displacement inside a level 4 match with at least four bytes
remaining. Start uses displacement 0 only. Best reports the furthest
stage reached anywhere, giving priority in descending order to another
four-byte hit, exact source compared, same slot replaced, key mismatch,
no source, rep priority and no probe. Insertion flags summarize the
frame, not a separate simulation for every earlier instant. The
diagnostic counts opportunities, not cost-effective matches. Results
describe 79 and cannot be attributed directly to release AST.

In medium the start alone shows 5,540,898 different slots, 3,903,743
unprobed, 2,885,477 missing source insertions and 154 preemptions.
Considering all eligible displacements gives just 10 same-slot
replacements. Asking for a larger table without changing the key
would leave most of these matches unreachable.

## 1105–1106 | Earlier matching, ordinary Zstd decoding

NL Desktop on logical CPU 0. Use the 48 development blocks from 1092
and the same timing scope as frontier.md. Each measurement includes
a profile byte. Three rotated trials. Sum per-block medians. Mode 0
has AST 1064 integrity checking. The other profiles in these two
diagnostics have no extra checksum. Every timed result is decoded
and compared to all input bytes. The 10 overlapping control sizes
in 1105 agree with 1092 on all 48 blocks.

* 154–159 use 2^16 four-byte hash slots. 160–165 repeat with 2^17.
  Test minimum combined match 4, 5, 6 at stride 3. Then minimum 5
  at stride 4, stride 2 and stride 3 without one backfill. A hit can
  grow on either side within the accessible prefix and literal run.
  Repcodes are unchanged. Accepting every four-byte hit made medium
  bigger and slower to restore than requiring five with the same
  table and stride (160 vs 161). Increasing density also hurts easy.
* 166–177 use 2^17 slots. Even mode stride 3, odd mode stride 2.
  166/167 test the same condition as 161/164 with a centered XOR
  and two masks, handling the first accessible position separately.
  All 96 paired block sizes match. 168/169 only test five bytes forward.
  170/171 hash five and check five. 172/173 hash five and check six.
  174/175 hash six and check six. 176/177 hash seven and check seven.
  1106 includes the original scalar controls in the same run.

| Medium 64 MiB, 1106 | Bytes | Encode ms | Decode ms |
|---|---:|---:|---:|
| Level 1 | 31,540,341 | 97.189 | 38.163 |
| Level 4 | 26,341,361 | 175.536 | 39.075 |
| 79 | 30,103,948 | 96.293 | 36.487 |
| 164 | 27,070,229 | 171.143 | 39.051 |
| 167 | 27,070,229 | 143.530 | 38.597 |
| 169 | 27,260,627 | 129.280 | 38.363 |
| 175 | 27,680,514 | 123.663 | 37.501 |

167 cut encode time by 16.1% vs 164 here but regressed on hard
(37.501 to 41.991 ms). 169 gave up 190,398 bytes vs 167 to remove
another 14.250 ms from medium. 175 offers lower decode time.
Even with the competitors included among selectable methods, the
combined 1106 lower bound at both level 1 time budgets is 99,424,624
bytes vs level 4's 96,629,170. Whole-block selection alone cannot
close this 2,795,454-byte gap within the measured choice set.

## 1107 | Automatic, with checksum

Replace only 151's general-data parser. Use 169 for mode 178, 175 for
179. Preserve text, flat, tiny and XXH3 verification paths. The new
table has 256 KiB more index storage per active general-data worker
than 151. This is an allocation calculation, not measured peak RSS.
Use the complete four sets, all 4,000 files, one warm-up followed by
four rotated rounds. Sum per-set medians. Exclude file loading and
the separate full byte comparison. Include dispatch and both worker
barriers as in 1096.

| Codec | Bytes | 1 encode ms | 1 decode ms | 20 encode ms | 20 decode ms |
|---|---:|---:|---:|---:|---:|
| 1064 | 1,533,264,085 | 1,682.868 | 690.480 | 148.429 | 96.813 |
| 151 | 1,523,567,096 | 1,682.358 | 671.604 | 161.000 | 104.691 |
| 178 | 1,505,098,531 | 1,930.412 | 675.629 | 180.772 | 106.489 |
| 179 | 1,508,939,237 | 1,864.808 | 665.024 | 175.476 | 104.861 |

Both thread counts gave the same sizes. All 160 complete set round
trips passed, including warm-ups. In 178 vs 1064 medium alone accounted
for 22,688,300 bytes of the 28,165,554 saved. The additional 23.569 ms
of medium encode time accounts for 73% of the 32.343 ms total penalty
at 20 workers. In 179 vs 151 the medium penalty was 13.428 of 14.476 ms.
The small aggregate decode difference at 20 workers between 151 and
179 (0.170 ms) is not evidence of a repeatable speed difference.

## Decision and next experiment

Keep 1064. No Silesia run. All three general-data variants change
probe density, key or table size, so comparing 151 to 179 cannot
assign the cost to just one. Isolate the two hash loads and the
dependent source reads with equivalent-output parsers. Compare 175
with a pipelined version that speculates only on reads, never writing
table entries beyond the accepted match. Verify identical sequence
decisions before interpreting timing. Use 179 as the checked control.

## Reproduction

Use the paths and x64 shell in frontier.md. Run trace.ps1 with -Probe
for 1104. The first attempted link reused the Objects parameter name
for a local array in PowerShell. The corrected script keeps a separate
traceObjects array. No failed build was used. Run build-frontier.ps1
without switches for the other three. Use CPU 0 except for the last
command, where affinity FFFFF enables all 20 processors. Capture stdout
in the order shown.

    probe.exe <Baseline> > results/1104.csv
    frontier.exe <Baseline> --flanks > results/1105.csv
    frontier.exe <Baseline> --windows > results/1106.csv
    frontier.exe <Baseline> --probes 1 > results/1107/one.csv
    frontier.exe <Baseline> --probes 20 > results/1107/multi.csv

Validate
from the source directory with the earlier reference CSVs present.

    py -B probe.py results/1104.csv
    py -B bound.py results/1105.csv
    py -B bound.py results/1106.csv
    py -B full.py results/1107

Measured executables and source snapshots are under AST Bench/research1075.
The common DLL and codec object inputs are the same as 1092.

