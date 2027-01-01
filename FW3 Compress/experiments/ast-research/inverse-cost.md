# Costs of conditional literal recovery, 1204–1208

Laptop i7-12700H only. Development and validation were separate.
No use of the desktop, changes to production, Silesia tests or new
competitor baselines. These AVX2 prototypes require trusted input.

## Reproduction

Use the tools and flags of [1199–1203](pair-lab.md). Arguments start
with Baseline, next573.dll and lane573.dll. For 1205 and 1207 supply
direct573.dll in the third position instead. Replace -LaneLab with
-DirectLab in the 1196 build. The resulting DLL has SHA-256
dae692c97ed08c7f22a51ae8c1832b3d2150d32b05bb906b8ee5ef4a2ed39f6b.
The two pool drivers also compile the pinned threadpool.cpp. Run each
pool driver with width 1 then 20. Concatenate CSVs without repeating
the header. Exclude file I/O and byte comparisons from timings. Include
all model bytes and the tagged compressed stream in packed sizes.
Sizes assume external frame boundaries. Exact commands and sources
for individual builds are in AST Bench/research1075 under the study ID.

| ID | Driver and extra arguments | Validator after python |
|---|---|---|
|1204|inverse-cost.cpp|inverse-cost.py [results/1204.csv](results/1204.csv)|
|1205|direct-pool.cpp W|direct-pool.py [results/1205.csv](results/1205.csv)|
|1206|lift-select.cpp|lift-select.py [results/1206.csv](results/1206.csv)|
|1207|select-check.cpp paths in manifest order|lift-check.py [results/1207.csv](results/1207.csv) --select|
|1208|lift-pool.cpp W --select|lift-pool.py [results/1208.csv](results/1208.csv) --select|

## 1204 | Replay actual literal streams

Capture the 1201 mode 4 decoder's literal input after entropy decoding
and its output before match copying. For medium, 141 of 146 frames
had two layers, with 6,058 blocks, 189,654,770 literal bytes and 93
split buffers. All frames passed full restoration. Replay in memory,
one warmup, seven rotations. The following times are sums of frame
medians for just those 141 frames. Buffer preparation and comparisons
are outside the timers. The replay does not include the rest of the codec.

| Mode | Work | ms |
|---|---|---:|
|0|Copy only|6.752|
|1|Restore even positions|16.339|
|2|Restore odd positions from intermediate|16.349|
|3|Original inverse plus copying out for replay|34.216|
|4|Two passes to destination|32.357|
|5|One fused AVX2 traversal|67.674|
|6|1 KiB pieces|35.473|
|7|8 KiB pieces|33.823|
|8|Two passes in place|33.801|
|9|Fused in place|67.261|
|10|Reconstruct both tables|0.543|

The fused implementation must feed the first lookup into the second
within each vector. This dependency is a plausible cause of the
slowdown. Reject it and small tiles. The original callback already
combines its first pass with writing the new buffer. Copy-only timing
is not an additive cost that can be subtracted from mode 4. The
kernel harness also checks aliasing, unaligned starts, lengths near
128 KiB, tails and guard bytes. An early harness failure came from
reusing incomplete tables left by intentional malformed-header tests.
Reset both maps and the layer count after those tests.

## 1205 | Decoder-owned storage

Build the compressed and baseline frames once. Place both in read-only
pages for all decode tests. Only use the decoder's writable literal
buffer for contiguous, non-raw literals with the expected owner.
Preserve the original decoder's padding. Raw and split sources always
use scratch. All 12,264 frame restores compared equal to the original.
Per-width process peak working sets including the harness were 1,636.2
and 1,643.5 MiB. Medians of six timed rotations after warmup, in ms.

| Mode | Stream and callback | One worker | Twenty |
|---|---|---:|---:|
|0|573 on original DLL|551.640|63.090|
|1|573 on instrumented DLL, hooks disabled|543.010|65.467|
|2|573 with scratch copy|542.191|65.760|
|3|573 with direct no-op where possible|550.498|64.596|
|4|Two layers, scratch|574.391|71.959|
|5|Two layers, direct where possible|578.643|69.992|

Mode 5 used writable storage for 173,589,249 bytes and fallback for
16,065,521. It won 3/6 single and 5/6 parallel comparisons vs mode 4.
The latter median decreased 2.73%, still 10.94% slower than 573.
Keep the direct callback experimental. The two DLL control timings
also differ, so avoid attributing small timing changes to the hook.

## 1206 | Skip weak contexts

Score each layer separately using the frequency difference times
the log ratio of the global target and source frequencies. The score
estimates bits saved. Require an average of at least 1/64, 1/32
or 1/16 bit per literal. Modes 5–7 use the full first block. Modes
8–10 train on the first three quarters and require the same threshold
on the remaining pairs using the frozen training distribution. No
second parse or extra model field. Mode 4 is the original two-layer
candidate. The tag alone costs one byte even on skipped frames.

| Mode | Saved B vs 573 over 2.44 GB | Medium one / two layers |
|---|---:|---:|
|4|1,812,015|0 / 141|
|5|1,832,692|1 / 138|
|6|1,823,179|1 / 136|
|7|1,821,684|2 / 133|
|8|1,720,487|4 / 116|
|9|1,709,144|7 / 107|
|10|1,717,417|9 / 95|

All 4,672 restores passed. Every threshold bypassed hard, removing
the old false activations. The untransformed easy, hard and random
sets each grew by the 146 mode bytes. Select 5 for size and 10 for
less work. Do not rely on single-sweep timings for promotion.

## 1207 | Independent local inputs

[Manifest](results/hold1207.csv) with bytes and SHA-256. The first
file is from WindowsDesktop 8.0.34, the font is in Windows/Fonts
and the rest are in System32. One warmup and ten timed rotations,
sums of frame medians. All 990 restores passed, including byte-identical
compressed frames for the scratch and direct versions of policy 10.

| Test | Policy | Active / 18 | Packed B | Encode ms | Decode ms |
|---|---|---:|---:|---:|---:|
|0|573|0|23,478,459|156.582|51.014|
|1|4|17|23,364,076|160.571|54.493|
|2|5|17|23,364,076|159.854|54.772|
|3|10|9|23,342,544|157.056|53.005|
|4|10 direct|9|23,342,544|156.748|53.244|

Policy 10 saved 135,915 B vs 573. It avoided all six font transforms
but still grew dbgeng.dll by 25,751 B. Four of five DLLs shrank.
Direct vs scratch split the decode wins 90/180. Use the existing
scratch version for the pool. Treat these validation files as spent.

## 1208 | Check selection on the full medium queue

Use the same harness as 1203, with --select. Six rotations after
warmup. All 6,132 restored frames matched. Each size and prefix length
agrees with 1206. Process peaks with input, output, slots and contexts
were 1,844.6 and 2,151.5 MiB. Median wall times below in ms.

| Workers | Policy | Packed B | Encode | Decode |
|---|---|---:|---:|---:|
|1|573|237,087,576|1392.272|542.022|
|1|4|235,266,067|1471.440|582.934|
|1|10|235,369,721|1451.956|568.736|
|20|573|237,087,576|212.135|66.512|
|20|4|235,266,067|235.818|75.364|
|20|10|235,369,721|229.364|70.449|

Policy 10 cut encode and decode time vs policy 4 by 1.32% and 2.44%
on one worker and 2.74% and 6.52% on twenty. It gave up 103,654 B
of savings on medium. Neither candidate beat 573 in any of the six
paired comparisons at either worker count. These are laptop results
from the same run. Parallel timings are not transferable to the 265K.

## Decision

Keep 573 as control and retain policies 4 and 10 for research only.
The layer lookups dominate the literal transform. Another scratch
buffer change alone is unlikely to close the speed gap. The veto
helps on a shifted distribution but the first block cannot see a
later phase change. Consider a cheap transform learned from short
local segments only if its signaling and inverse costs can be bounded.

The next speed study should return to the sequence builder using
the 1179 phase evidence. Isolate dependent hash-table reads, candidate
verification and stores at unchanged sampling positions. Compare to
the prior index and sampling trials before modifying the parser.
Require byte identity or measure the changed coverage separately.
Keep the Silesia target and production 1064 unchanged.
