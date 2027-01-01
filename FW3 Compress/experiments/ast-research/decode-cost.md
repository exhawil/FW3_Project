# Reading and executing short matches, 1229–1238

Local i7-12700H, in memory, 4 MiB independent frames. All times in ms.
No production change, remote work, competitor refresh or Silesia rerun.
The encoder is [654](prefix-lab.md). The reader uses the same frame
syntax, address inverse and checksum. These are research adapters for
trusted input. None of the tests establishes general malformed-input safety.

## Build and reproduction

Use the existing x64 1228 toolchain, original 948 optimized objects,
scratch codecs.h and local lzbench tree. Per-run source and executable
snapshots and commands are under AST Bench/research1075/ID. Use pwsh
from a VS developer shell. The [generator](decode-lab.ps1) checks the
exact upstream zstd_decompress_block.c digest. It patches a scratch
copy only. For 1229–31 first build the encoder objects with g1228.cmd.
Then use dgID.cmd with modes -1, 1 and 2 respectively. The diagnostic
DLLs export counters or a per-thread selector. Only the single-worker
meter uses global mutable buffers. The generated C source retains
the upstream license header.

For fixed readers invoke build-frontier.ps1 as for 1224 with
-StreamGate -ShortParser 573 -WalkLab -WalkFixed 654 -Segments and
-DecodeLoop 10 or 15. This recompiles the codec from source, with no
meter, selector or dependency on g1228 objects. The immutable research
copies and hashes are as follows.

| ID | File | Loop | SHA-256 |
|---|---|---:|---|
|1232|next658.dll|10|d48e990c9453600e5c01c45f3f03ac542a039f698f6b3566d2b35dd1a3eb0737|
|1235|next659.dll|15|e5ae0883f3a50ff55bb5ee9a6caacec86a4039715d7017cf0e93c928ce6c02ba|

Compile drivers with labID.cmd. Redirect stdout to results/ID.csv.
Run py -B decode-check.py results/ID.csv from this directory for
each ID. Keep results/1224.csv for reference lengths. All timed
decodes check complete output after stopping the timer. The packed
sizes include all AST layer headers, map and digest. Frame lengths
and ordering are supplied by the harness as in 1224.

## 1229 | Locate the regression

Run decode-check.exe Baseline next573.dll next654.dll decode1229.dll.
[Raw data](results/1229.csv). Each of 146 medium frames is encoded
by both archived encoders. Alternate their order after one warmup
for four rounds on CPU 0. Decode each stream twice per trial.
Wall uses the same unmodified 573 reader for both streams. The
diagnostic version splits the normal sequence loop into reading
commands into an array and executing that array. Read includes
offset, length, repeat history and FSE state work. Execute includes
literal and match copying with bounds checks. These are separate
measurements with extra memory traffic. Do not add them or subtract
them from wall time. Neither includes the split-literal path, which
is counted separately. No long-prefetch blocks were reported.

| 94 normalized medium frames | 573 | 654 |
|---|---:|---:|
| Main-loop commands |16,881,630|20,294,280|
| Split-literal commands |22,509|19,938|
| Copies of up to six bytes |1,661,855|6,028,929|
| Zero-literal commands |5,046,838|6,609,312|
| Distances at least 512 KiB |1,366,034|943,156|
| Read commands |121.494|139.157|
| Execute commands |81.832|84.545|
| Integrated decode |329.561|342.109|

The unchanged 52 frames had identical command counts and integrated
times of 158.428 and 158.833. Shortening the key increased command
count by 20.2% on the affected frames. Reading those commands
accounted for the larger time increase in the split experiment.

## 1230–1231 | Rearrange the reader

Use the 1229 driver with the respective study DLL. Test every fifth
frame, 11 regular and 19 normalized, one warmup plus six rotations
with all ten choices on each. Sum per-frame medians. 2,100 checked
restores per run. CSV mode 0 is the archived decoder, 1 the rebuilt
native path, 2–9 the eight new variants in each study.

[Reader](decode-fast.inc). When all fields fit in the current
64-bit accumulator, read the additional bits for distance and both
lengths, advance three independent entropy states and reload once.
Zero-bit fields use the regular bit reader. Resolve the distance
from the previous three offsets independently of the length reads.
Preserve zero-literal swaps, the decrement special case and invalid
zero handling. For the last command, 32-bit builds or a command
requiring another refill, use the existing reader. The fixed paths
leave split literals and long-distance dispatch unchanged.

| Experiment | Archived | Rebuilt | Selected variants |
|---|---:|---:|---|
|[1230](results/1230.csv)|98.714|97.147|Loop 4 conditional selection 94.144, packed states 95.409|
|[1231](results/1231.csv)|99.401|97.938|Loop 9 packed states 92.797, loop 10 conservative bit bound 92.765, loop 15 rare branch 92.758|

Prefetching the current match immediately before execution increased
time to 99.263–106.088 in 1230. Collapsing all recent and explicit
distances into one selector in 1231 took 101.196–102.697. Loop 10
uses the conservative 30-bit limit on extra data, with at most 26
transition bits. Loop 15 compares the actual sum to available bits.
It separates one extra offset bit from the zero-bit and direct cases.
Both won 30/30 against each control in 1231. The 0.007 ms difference
between these candidates was too small to decide from the screen.

## 1232–1236 | Fixed binaries

Use decode-full.exe Baseline next654.dll next658.dll 658, or substitute
next659.dll 659. Use the persistent FIFO pool from 1214, pin one
worker to CPU 0 and leave 20 workers to Windows. A warmup excluded from
summary statistics is recorded as trial -1. Alternate pairs.
Medium uses four single or eight parallel encode/decode pairs, then
six or eight more pairs reusing the same compressed data. Other sets
use one warmup plus six restore-only pairs. Validation, first-touch
of the output buffers, startup and file loading are outside timing.
Every frame matches the 654 packed bytes, including unchanged routes.
Both candidates give 1,493,113,887 bytes across the four sets.
Each run verified 14,308 restores plus cross-checks.

| Medium | One worker 654 / new | Wins | 20 workers 654 / new | Wins | Process peak MiB |
|---|---:|---:|---:|---:|---:|
|[1232, 658](results/1232.csv)|533.275 / 510.038|10/10|61.552 / 61.180|8/16|2438.66|
|[1235, 659](results/1235.csv)|524.382 / 493.812|10/10|62.970 / 61.443|12/16|2441.85|

Peak includes the harness, both codec contexts, input, output, packed
buffers and reference bytes. The 659 restore-only portion on medium
fell 5.56% and 2.72% for one and 20 workers. Parallel decode time
changed by +0.56%, −1.18% and +0.25% on easy, hard and random.
These small differences do not show a consistent gain on those sets.

[1233](results/1233.csv) appends the [96 SysWOW64 DLL paths](results/hold1233.csv)
in manifest order to the 658 command. 391,473,240 input bytes, 157,184,012
packed bytes. Single-worker decode fell from 315.690 to 296.738 ms
(8/8 wins). Parallel rose from 37.285 to 37.696 ms (7/14 wins).
Peak 1,549.27 MiB.

For [1234](results/1234.csv) and [1236](results/1236.csv) use
decode-edge.exe Baseline next573.dll next654.dll and the new DLL.
Per reader, 460 restores using 573 and 654 streams, of which 86 use
normalized addresses. A guard page immediately follows the input
and output buffers. Exercise actual normalized bytes, short distances,
short repeats, long runs and text-like patterns. Check rejection
of a modified digest, a one-byte truncation and output short by one
byte in each case. All checks passed.

## 1237–1238 | Decision

[1237](results/1237.csv) runs decode-trio.exe Baseline next573.dll
next654.dll next659.dll 659. All six execution orders once on CPU 0
and twice in mirrored order with 20 workers, after one warmup. The
three versions share the worker pool with separate contexts and
packed references. 8,760 checked round trips. Peak 2,610.63 MiB.

| Medium | 573 | 654 | 659 | 659 wins vs 573 |
|---|---:|---:|---:|---:|
|Packed bytes|237,087,576|236,699,122|236,699,122| |
|Encode 1|1317.716|1342.722|1343.080|0/6|
|Decode 1|517.391|529.575|498.687|6/6|
|Encode 20|195.704|187.155|169.665|12/12|
|Decode 20|61.684|61.689|61.571|7/12|

The 654 and 659 encoder algorithms are the same. Do not attribute
their large parallel encode difference here to changing the reader.
In 1235 the same two encoders differed by just 0.18%. Parallel decode
gains on medium did not persist. Single-worker decode did improve,
including against 573. One-worker encode still took 1.92% more time
than 573 and lost every pair.

[1238](results/1238.csv) appends [192 separate file paths](results/hold1238.csv)
to the 659 full command. Check SHA-256 and concatenate in listed order
in RAM. Group 0 comes from dotnet/shared/Microsoft.NETCore.App/10.0.16,
1 from dotnet/packs/Microsoft.NETCore.App.Ref/8.0.34/ref/net8.0,
2 from VS 2022 BuildTools VC/Tools/MSVC/14.44.35207/lib/x64 and
3 from Windows/Fonts. 204,139,547 B to 51,893,857 B, seven normalized
frames. Single decode 131.020 to 123.123 ms (8/8), parallel 17.151
to 16.312 ms (13/14). Peak 884.36 MiB. Held-out tests use two full
pairs plus six restore-only pairs on one worker and six plus eight on
20 workers. Both manifests are now spent. The inputs differ between
1233 and 1238, so never compare those rows directly.

Keep 659 as the next research candidate, preserve 573 and 654.
Next investigate the one-worker encode loss with 659's decoder fixed.
Compare the sequence cost of six-byte copies against the original
seven-byte strategy and measure effects on both decode and encode.
Do not assume the local SMT gain carries over to the 265K.
