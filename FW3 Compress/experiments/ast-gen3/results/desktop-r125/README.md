# Gen3 R125-127. Encode a bit-reversed interval sixteen states at a time

Base fe4bead, Gen3 R112. Use the R107 private DLL with R112's
scheduler. All runs on NL Desktop, Core Ultra 7 265K. This changes
how the encoder constructs tables, keeping every packet byte and the
installed 1.1.77 reader. No adaptive branches in decoding. The
previous [R124 trial](../desktop-r114/README.md) rotated the symbols
for each short copy and incurred costs in both directions.

## State map

A normalized model assigns a symbol f consecutive input indices
starting at h. Its encoder entries must contain 256 plus each of
the 8-bit reversals of h through h+f-1 in ascending order. The
current encoder labels the 256 positions, walks all labels and
increments a per-symbol cursor to build the final map. The
[earlier experiments](../../../ast-research/pulse.md) used bitset
enumeration or lists for quarters of the state space.

For f <= 16 each low nibble occurs at most once. Iterate the sixteen
possible reversed low nibbles in increasing order at compile time.
For each start residue and length, keep the selected values as the
upper halves of output bytes. The lower halves are a mask. If the
selected residue wraps below the start residue, the high input
nibble increments once. A mask and XOR fill all sixteen lower
halves with the reversal of either the original or next high nibble.
There are 256 rows of 16 bytes, plus 32 bytes for the high nibbles.

For f > 16 take the smallest power of two L with f <= 16L.
The low log2(L) source bits partition the interval into L stripes.
Visit residues in bit-reversed order. The remaining input after
removing those bits is contiguous and has 8 to 16 entries. Reuse
the same row operation, shift its result and prepend the stripe
number. Widen to 16 bits and add the state bias in registers.
The writer owns 15 spare words for each independent table, or after
the last of six contiguous tables populated in order. Every live
entry overwritten by a preceding vector store gets its final value
during the later write. No downstream operation consumes the pad.

## D245-251

[R125](capture125.py) recorded normalized counters with one worker
on R112, checking each packet and every restored byte. Use the counts
only. Disregard timings while printing diagnostics. There were 36,393
tables on easy, 42,014 on medium and 77 on hard. [D246](maps/summary.txt)
compares [three implementations](map.cpp) over those exact tables,
one warm pass and 12 measured passes on one pinned worker in rotating
order. Each one must reproduce all 256 entries of every map. Both
new variants also verify all 32,896 nonempty intervals independently.

| All maps in one stream | Scalar ms | Stripes ms | Paired change | Special case for one slot ms |
| --- | ---: | ---: | ---: | ---: |
| Easy | 16.139 | 2.935 | -81.78% | 3.361 |
| Medium | 18.321 | 3.215 | -82.53% | 4.090 |
| Hard | 0.026 | 0.005 | -82.32% | 0.005 |

These numbers measure map reconstruction only. The scalar loop
reimplements the R112 assignment in a standalone driver. Reject
the branch for a single slot. [D247](stripe/summary.txt) R126
integrates stripes on their own. Six pairs, alternating execution.
Serial pack time fell 3.71% on easy and 1.98% on medium. Parallel
packing took 6.14% and 2.53% longer respectively.

R127 also reuses channel-vec.hpp from the [1890 experiment](../../../ast-research/match-end.md).
That earlier run on a different CPU and an older engine varied
across worker counts. The calculation retains exact integer rounding
using AVX2 division. Each numerator fits in 24 significant bits and
a noninteger quotient below 256 is at least 1/43690 from the next
integer. The maximum spacing directly below 256 is 1/65536.
The maximum quotient is 256.5. Counts of zero stay zero.

[D251](checks) repeated the interval test in MSVC AddressSanitizer
with exactly n+15 writable words for each interval. It compared all
954,473,585 valid (count,total) pairs to scalar integer division and
tested masked loads and stores on four array lengths. The ASan
standalone test covers the primitives. The integrated DLLs are
release builds. Ownership, buffered pipeline, CLI and malformed
packet suites passed. D250 failed to launch the tests with a wrong
ASan runtime path. Discarded that job, checked the exact runtime
path and reran it in D251.

## R127 timings

All times are ms, medians of separate arms. Percentages are medians
of changes computed within pairs, excluding warmup. Positive time
changes are slower. [D248](vector), [D249](shared-reverse/summary.txt)
and [D254](confirm/summary.txt) time immutable preplanned RAM jobs
with input materialization outside the timer. The ordinary benchmark
uses two encoder pools, one per arm. D249 and D254 use one common
pool with separate contexts so that the two implementations reuse
the same Windows threads. We report both the combined result and
the common-pool confirmation separately.

| Panel | Workers | Pairs | R112 pack | R127 pack | Change | R127 faster | Unpack change |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Easy | 1 | 12 | 398.843 | 383.218 | -3.92% | 12 | -0.53% |
| Medium | 1 | 12 | 1050.534 | 1017.175 | -3.22% | 12 | +0.00% |
| Easy | 20 | 32 | 46.828 | 46.649 | +1.27% | 15 | -1.73% |
| Medium | 20 | 32 | 102.633 | 101.394 | -1.10% | 19 | +0.33% |

On just the 20 confirmation pairs per panel from D254, easy pack
changed +0.13% and medium +0.22%. The serial cycle counts fell
4.03% and 3.24% respectively. The data do not establish an overall
parallel speedup. The unchanged decoder also varies across runs.

[D255](exe/summary.txt) is a separate 203,281,688-byte stream of
511 executables. Its manifest matches the R102 exe103 set. Twelve
pairs per worker count including both argument orders. Packet size
78,860,545 in both arms. One worker took 327.959 vs 322.352 ms for
pack (-2.01%, 12 wins) and +0.26% for unpack. Twenty workers took
36.483 vs 36.186 ms for pack (-0.25%, six wins) and -0.35% for unpack.

[D256](stripe-reverse/summary.txt) repeated the R126 parallel check
with shared workers and reversed DLL order. Across D247 and D256
the twelve paired pack changes were +4.29% on easy and +0.82% on
medium. Keep the vector normalization in R127.

[D257](cycles/summary.txt) is an additional 20-worker experiment
using QueryProcessCycleTime around packing. It counts process cycles
while all participating threads run. Do not equate this with
instructions retired or power. Twenty paired comparisons per panel
over both argument orders. Easy pack changed -4.42%, 13 wins,
and cycles changed -4.80%, 16 wins. Medium pack changed -1.24%,
12 wins, and cycles changed -0.95%, 15 wins. The elapsed time
changed considerably between D254 and D257. These instrumented
timings are separate from the table above.

## File runs and decision

[D252](files) and [D253](files-reverse/combined.txt) measure fresh
CLI processes including input, output, flush and publication. Each
input is one 610,000,000-byte file assembled outside timing.
Eight measured pairs per panel, both orders. All 40 timed pairs
and warmups verified byte-identical archives and complete restores.

| Input | Archive bytes | Pack | Unpack | Peak working set during pack |
| --- | ---: | ---: | ---: | ---: |
| Easy | 50,816,646 | -1.13% | +0.48% | +0.06% |
| Medium | 220,895,009 | +0.94% | -1.06% | +0.16% |
| Hard | 591,907,956 | +0.89% | +0.94% | -0.36% |
| Random | 610,003,624 | -1.43% | -0.68% | -0.02% |
| Independent DLLs | 216,092,148 | -0.49% | -0.62% | +0.18% |

Adopt R127 for lower encoder cost. It won 36 of 36 single-worker
packing pairs and reduced process cycles in 31 of 40 parallel
comparisons. The file data are mixed. Hard used only 77 maps,
so the observed fluctuations on hard and random are not evidence
of benefits from table construction. No decoder or size improvement
is claimed. No installer, Gen1, Gen2 or Silesia changes.

Both DLLs are 3,226,112 bytes. The clean build omits the rejected
singleton branch and matches the incremental build's .text SHA256
90516b2d6438104cbfcf174474ccf92946b59b361a84f47b0ea14b6f2ce2b7ee.
The R112 control .text SHA256 is
867169eb02858292cb1adb0726e0d620766a3a9e2893583376b61e911794f4f4.

## Reproduction

1. At fe4bead build the control via route-build.ps1 in an empty
   scratch folder. The R112 control DLL is the R107 codec. Call
   build.ps1 here with that Control, a new Scratch per Trial and
   capture125, stripe126 or vector127. This uses the control's
   prebuilt C objects and rebuilds cmd-native.cpp. Use the R82
   paired82 driver with the installed FW3Ast.dll, control, trial,
   input directory, worker count and measured pair count.
2. For D245 set workers to 1 and pairs to 0. Save models.tmp under
   the panel name (uint16_t symbol count then 53 uint16_t counters
   including padding). D246 compiles map.cpp with clang-cl /O2
   /clang:-O3 /clang:-march=x86-64-v3 /std:c++20 /EHsc /MT.
   Run it once per captured panel, then maps.py with the results
   folder. D251 compiles guard.cpp with MSVC /O2 /Zi /std:c++20
   /EHsc /MD /arch:AVX2 /fsanitize=address /constexpr:steps2000000
   with ast-research on the include path. Use the D207 checks
   and the R112 pipeline-check and CLI executables.
3. For D247 and D248 use six measured pairs for each worker count.
   D249 and the confirmation trials generate a second driver from
   paired.cpp via pair.py and build using the same include paths
   and flags. It runs both encoders on the same worker threads
   with separate contexts. The pool barrier publishes the selection
   before dispatch. An installed decoder pool stays fixed. D249
   swaps both the DLL arguments and the panel order vs D248.
   Run ram.py stripe, ram.py vector, ram.py vector shared-reverse.
4. D252 and D253 run the R82 io-pairs driver without --per-arm.
   Use two copies of the same R112 CLI, each next to its own
   route.dll. D252 places R112 first. D253 swaps argument and panel
   order, using the clean R127 build. Use the R76 independent.ps1
   recipe for DLLs. Source manifest matched R76. Run the R82 cli.py
   with files and files-reverse, in that order.
5. D254 and D257 use ten measured pairs per argument order and
   panel, 20 workers. Generate D257's driver with the additional
   argument cycles to pair.py. Run confirm.py confirm and
   confirm.py cycles. For D255 run the R90 EXE recipe with the shared
   driver under the name paired87.exe. Use R102 exe.py with an
   absolute results directory and the R102 exe103 sources.csv.
   D256 is the R126 repeat with six more parallel pairs in reverse
   order. Run confirm.py stripe-reverse. [Inventory](inventory.txt)
   lists transferred executable and script hashes. D250 is retained
   there for traceability only. No payloads are included.
