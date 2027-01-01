# Measuring and reducing literal reconstruction

1937–1945. Local i7-12700H, Windows x64. Clang targeting Alder Lake.
Use [1929](isolate.md) as control. RAM frames of at most 4 MiB with
all emitted bytes. Each fixed class contains 610,000,000 bytes and
1,000 files. No change to Silesia, competitor baselines or release.

## Measure each part of the actual restore

[1937](results/1937.csv) builds [timers](literal-timing.hpp) into
the lean adapter. Separate the literal table and expansion work from
command parsing, copying, mapped operand reversal and digest updates.
The first diagnostic failed accounting because encoding also used
some timer slots. Discard that output. [literal-meter.cpp](literal-meter.cpp)
resets both meters after packing and before the restore timer. Match
the bytes produced by 1929 and compare all reconstructed input. Use
one warmup and three measured repetitions on CPU 0. The table gives
medians of sums by pass in ms. Nested timers, clock overhead, OS
scheduling and independent medians prevent exact addition. Other
includes uninstrumented framing, standard paths and digest finalization.

|Class|Total|Read commands|Copy|Literal total|Of which tables|Of which symbols|Inverse|Digest updates|Other|
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
|Easy|217.756|93.607|87.005|20.281|7.293|12.877|0|11.267|5.416|
|Medium|594.954|173.979|151.802|178.416|20.287|157.681|64.952|15.464|2.905|

Medium expands 157,472,055 coded symbols into 177,555,455 bytes.
Easy expands 12,619,378 into 14,135,103 bytes. The symbol loop on
medium alone consumes about 26.5% of instrumented restore time.

## Four parallel bitstreams

[literal-batch.cpp](literal-batch.cpp) extracts 2,675 and 6,056
private literal sections from 140 easy and 146 medium frames. Parse
the dictionary once, keep sections hot and rotate the starting reader
by frame and pass. Compare every decoded length, consumed length and
byte to the reference. One warmup and five timed passes on CPU 0.
Compare within-pass time ratios using the median percentage change.

[1938](results/1938.csv) tries four, five and three rounds per refill
in groups of three modes. Within each group use the original entry,
a packed high descriptor or a packed low descriptor. The descriptor
holds six bits of code length and two bits of output length. Four
codes consume at most 44 bits. The sum of four descriptors gives the
total output length after a six-bit right shift. Five refills of one
symbol each per lane would consume at most 55 bits, so five rounds can
share a 64-bit load even after realignment. Three rounds cost 4.86%
to 6.00% on medium. Five with a high descriptor saves 3.01%.

[1939](results/1939.csv) uses four and five rounds in the first six
modes. Modes 6–11 place a one in the unused low bit after each load.
Counting trailing zeros at the end gives the shift distance without
summing lengths. Modes 12–17 also pack two consecutive symbols into
one 64-bit store. [duo-wide.hpp](duo-wide.hpp) statically bounds the
extra store within 64 padding bytes even on malformed groups. Mode
12 costs 11.64% on medium. Mode 17 with five rounds and low descriptor
saves 2.00% on easy and 3.95% on medium, 158.010 to 152.453 ms on
medium using separate medians.

## Complete codec

[1940](results/1940.csv) uses mode 17 in a separate DLL. All 584 frames
match 1929, 1,485,577,655 bytes with 1,156 malformed probes rejected.
[1941](results/1941.csv) uses four alternating single-worker pairs and
six FIFO twenty-worker pairs after warmup. Verify 7,008 restores. Times
are independent medians in ms and paired median changes.

|Class|Workers|1929 encode|1940 encode|Change|1929 restore|1940 restore|Change|Restore wins|
|---|---:|---:|---:|---:|---:|---:|---:|---:|
|Easy|1|585.508|587.661|+2.28%|238.459|240.946|+1.22%|2/4|
|Easy|20|65.742|66.039|+0.44%|37.630|37.807|−0.23%|3/6|
|Medium|1|1603.293|1626.625|+1.53%|609.974|604.877|−0.27%|2/4|
|Medium|20|193.960|196.177|+0.68%|71.252|70.071|−0.76%|3/6|

The encode policy is identical. Its timing changes exceed the apparent
restore gains. Keep 1929. Switch to [avoiding symbols](literal-plan.md).

[1942](results/1942.csv) checks both protected edges of all 8,731
sections, rejects 69,848 truncations and checks 104,772 bit changes
against the original reader. Both reject 71,952 and agree on all valid
outputs. Another 672 checks use independently built one-bit streams with
one- or three-byte output, legal and overflowing, near zero and 128 KiB.
[1943](results/1943.csv) confirms 714 capacity cases and 71 refusals.
[1944](results/1944.csv) observes process peaks including test buffers,
604.414 vs 604.422 MiB on one worker, 881.293 vs 882.270 MiB on twenty.

[1945](results/1945.csv) compares [96 new files](results/hold1945.csv),
17,225,252 bytes. Both outputs total 5,800,439 bytes. Sums of per-file
medians over six rotations after warmup move from 40.019 to 40.365 ms
encode and 14.310 to 14.201 ms restore. DLLs account for the restore
gain. Headers and libraries both regress. Sources can share a toolchain
even after excluding previous hashes.

## Reproduction

Use numeric folders in Documents/FW3 Data/FW3 Compress/AST Bench/research1075
with their build commands and DLLs. For 1937 and 1940 supply Baseline,
duo1929.dll and the DLL under test to rank1937.exe and rank1835.exe
respectively. For 1938, 1939 and 1942 supply Baseline and duo1929.dll
to rank<ID>.exe with budget-reader.dll present. For 1941 use batch1941.exe
with Baseline, 1929 and 1940, then joint-batch.py results/1941.csv 1941.raw.
For 1943–1945 follow the [previous guard, memory and panel procedure](isolate.md#replay)
with just 1929 and 1940, 1929 again for the panel reference, and the new
manifest. [literal-check.ps1](literal-check.ps1) checks results without
running another benchmark.
