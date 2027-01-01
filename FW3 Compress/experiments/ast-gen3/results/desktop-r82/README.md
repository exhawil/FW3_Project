# Gen3 R82–89, repeat offsets in a three-byte walk

R81 control 43b11e4. NL Desktop, Core Ultra 7 265K. Installed 1.1.77
decoder. This tests the private Gen3 single-stream experiment. The
installed product and the Gen1 and Gen2 trees are unchanged.

## Search evidence and failed hypotheses

D145 [counts](attempts) cover all paired probes in the instrumented
direct parser. On medium, 60,465,355 of 90,621,325 pairs missed.
Continuation misses were 47,050,488 out of 60,463,697. Continuation
table hits averaged 9.89 bytes and recent-offset hits averaged 17.60.
A timestamp sample with fences every 509 probes often cost more than
the code of interest. In particular, the continuation miss reference
exceeded the measured sample. Do not subtract these into latency
estimates. Count classes 0/1/2 in the raw CSV are ordinary, mapped and
text. Outcome 0 misses, 1 repeats a distance, 2/3 take the table match
at or before / after the probe after backward extension.

All percentages below are medians of paired changes in elapsed time,
candidate over R81, with warmups excluded. Negative is faster. D146–147
and D149–151 have four timed pairs per setting. These are preplanned
RAM jobs on medium with one pinned thread and 20 unpinned threads.

| Trial | Experiment | 1 thread | 20 threads | Decision |
|---|---|---:|---:|---|
| D146 R83 | [AVX2 combined key and extension](fused) | +3.876% | +10.182% | Reject. Most matches do not need a full vector. |
| D147 R84 | [Single miss bound](loop) | −0.457% | −0.371% | Only two parallel wins, inconclusive. |
| D149 R85 | [Compile with D148 profiles](pgo) | +0.409% | +4.643% | DLL fell from 3,224,064 to 2,781,696 bytes but no speed win. |
| D150 R86 | [Specialize rank 1 on recent hits](recent) | +0.488% | +3.728% | Also lost all four easy serial pairs. |
| D151 R87 | [Recover up to two bytes on continuations](span) | −0.127% | −3.959% | Medium saved 358,027 bytes. Easy saved just 51 bytes and lost all four parallel pairs. |

## Why narrow the change

A recent-offset probe begins at p+2. Previously it could reclaim only
p+1. The previous probe in a two-byte walk already checked a four-byte
repeat beginning at p. When it missed with the same distance, recovering
both p and p+1 from that repeat is impossible. With a three-byte walk
the preceding probe instead checked p−1. Its failure does not rule out
a match at p. Keep initial probes unchanged. Only extend continuations
on the mapped 650 route. The previous match end and all table writes,
forward extension and frame boundaries stay fixed. The changed literal
and match lengths go through the same encoder and decoder.

R88 uses the already loaded word and a bounded two-byte read only if
p−distance is in range. XOR of the little-endian words gives zero for
a complete match, 1–255 if only the second byte matches, or at least
256 if it mismatches. The two predicates give a start at p, p+1 or
p+2. A short prefix keeps the guarded single byte extension.

## Adopt R88 for the Gen3 experiment

[D152](panels) and [D153](reversed) each ran one warmup plus four timed
pairs per dataset. D153 swapped executable order and used a clean
build with the same code section as D152. Both used lead81.exe with
its own route.dll and io-pairs --per-arm. Each run concatenates 1,000
pieces to one 610,000,000-byte file before timing, then launches the
file CLI for pack and unpack. This is not a filesystem benchmark of
1,000 separate file creations. All 100 restores passed byte comparison.
Repeated archives matched the corresponding warmup byte for byte.
Both DLL manifests matched the [D130 input](../desktop-r76/independent/sources.csv).

| Panel | R81 bytes | R88 bytes | Paired pack | Paired restore |
|---|---:|---:|---:|---:|
| Easy | 50,816,845 | 50,816,845 | −0.76% | +1.28% |
| Medium | 222,060,938 | 221,703,209 | +0.25% | −2.09% |
| Hard | 591,908,338 | 591,908,338 | −0.39% | −0.34% |
| Random | 610,003,624 | 610,003,624 | −1.64% | −0.06% |
| Independent DLLs | 217,200,120 | 216,892,616 | +0.08% | +0.41% |

[Combined medians](combined.txt) include both elapsed times in ms and
peak working sets in MiB. Run `python cli.py panels reversed` here.
Paired percentages are the median of individual time ratios, so their
sign can differ from the ratio of independent medians. The adoption
is for density. Speed changes are small and mixed. There is no new
decoder, persistent state, user selection, or extra allocation.

D154 [checks](checks) repeated the D140 suite with the clean R88 DLL.
MSVC ASan covers the test executables, not the separately optimized
DLL. [suffix.cpp](suffix.cpp) tests 11,141,120 position, distance and
word cases against a scalar reference on four paths. For suffix.inc
copy the generated scout.inc from the line starting with
`if constexpr(initial || experiment!=650)` to just before `start=q;`.
Build with the owned-check.cpp settings. Archives from D152/D153
decoded with the installed library. D154 additionally checked truncated
input, overwrite protection, guard regions and recovery after failure.

[D155](mapped) and [D156](mapped-reverse) ran six medium RAM pairs
per assignment. Serial pack time increased 0.302% and 0.283% respectively.
Parallel changes were +1.87% and −3.75%. R89 checks one preceding byte
and conditionally checks another. [D157](conditional) versus R81 gave
−0.145% serial and +1.893% parallel. [D158](direct-reverse) compared
R89 to R88 directly with exact cross-arm packet checks. R89 took
0.158% and 1.432% longer respectively. Keep R88. A future density
study could count shorter recent matches displaced by a higher-value
table hit. Keep the primary miss loop unchanged until that value is measured.

## Reproduction

* Build route.dll from 43b11e4 with route-build.ps1 into an empty
  directory on the build machine. Use that directory as Control for
  [build.ps1](build.ps1), with a new Scratch path for each Trial.
  This reuses unmodified objects and recompiles duo-pair.cpp.
  Trial names match the Python generators. The current route-build.ps1
  directly creates the adopted clean R88 build.
* For D148 use collect85. Put paired82.exe, the generated route.dll,
  R81 as control.dll, [train.ps1](train.ps1) and the D130 manifest as
  exclude.csv in an isolated folder. Run train.ps1 with a new empty
  output directory on the desktop. The separate [training](training)
  inputs comprise 62 MSVC binaries and 269 headers. Only hashes, sizes
  and control checks are recorded here. Merge both .profraw files with
  llvm-profdata merge and pass the resulting Profile to use85 for D149.
* Run paired82.exe with the installed decoder path, arm 0 DLL, arm 1
  DLL, input, worker count and timed pair count. Use zero pairs for
  audit82, one worker, redirect diagnostics to counts-PANEL.csv.
  D151 and D155–157 use PER_ARM (paired87.exe in the inventory).
  D158 uses the common-packet driver with R89 first and R88 second.
  For D156 R88 runs first. Other RAM pairs run R81 first.
  The driver preplans jobs, copies inputs outside the timed region
  and measures worker pools only. Each packet must match its reference
  and each restore must match the source including aliases. Sizes
  include stream header and group metadata. Cycle counts apply only
  to serial jobs. Run summarize.py on each RAM directory and add
  --per-arm for size-changing trials. [Binary inventory](inventory.txt).
