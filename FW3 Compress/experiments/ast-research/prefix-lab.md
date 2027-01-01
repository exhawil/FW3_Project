# Prefix history and index footprint, 1220–1228

Local i7-12700H only, 4 MiB independent frames. No desktop, competitor
or Silesia rerun. Keep 573 and the current production release untouched.
All tests use the existing one-shot AST research wrapper, checksum and
externally supplied lengths. This changes the encoder's choice of matches
without modifying the decoder or file syntax. Use only on trusted data.

## 1220 | Follow the entire write stream

[Audit](results/1220.csv), [instrumentation](prefix-audit.hpp). 1149–1154
already tested omitting writes with older parsers. 629 keeps every 573
decision while shadowing the same pair and backfill writes with a one-byte
shorter key, the same 18-bit index and the same odd multiplier. Both
queries precede the two writes. Exclude recent-distance wins from explicit
match attribution. All 584 frames matched archived 573 compressed bytes
and restored input. Probe counts and hits agree with 1209.

| Medium | Regular | Normalized addresses |
|---|---:|---:|
| Direct selections |8,070,691|11,241,415|
| Selections supplied by left / right insertion |3,398,123 / 2,720,438|4,927,700 / 3,699,886|
| Supplied by P+2 / E−2 backfill |1,078,423 / 873,707|1,439,777 / 1,174,052|
| Misses with a shorter hit |4,044,604|4,425,513|
| Of those, can extend backward |386,964|1,104,005|
| Original chosen source no longer available on same side |1,784,562|2,170,264|

Even the less used right insertion supplies millions of hits. On the
normalized route 24.95% of newly found pairs can extend backward.
These are overlapping opportunities. They cannot be summed as bytes
saved. A lost source can have a substitute, and future probes can change.
The audit's addedBytes counts best forward length while lostBytes compares
the original full span with the best forward length if the source changed.
Do not treat their difference as an estimate of savings.

## 1221–1223 | Which shorter matches are worth keeping?

Run [prefix-check.cpp](prefix-check.cpp) with Baseline next573.dll
probeID.dll and --audit, --screen or --second respectively for 1220–22.
Compile with labID.cmd from AST Bench/research1075/ID and build the
corresponding DLL with gID.cmd. Use build-frontier.ps1 with -Segments
-StreamGate -ShortParser 573 -WalkLab. Commands use the cached 948
objects and the 1210 driver include paths. Redirect stdout to
results/ID.csv. Validate each with py -B prefix-check.py results/ID.csv.

[1221](results/1221.csv) and [1222](results/1222.csv) each test 22
general frames from the 1210 development screen, one warmup then five
rotations, CPU 0. Use the sum of frame medians in ms. Include the
archived 573 control and its in-DLL equivalent. Check every restore
with the archived decoder. The times below are within-run comparisons.

| Run / variant | Bytes | Encode | Decode |
|---|---:|---:|---:|
|1221 / 573 archived|39,243,222|169.844|58.379|
|630 shorter by one byte|38,796,074|181.031|62.647|
|631 require full length|39,350,819|197.926|59.804|
|635 allow near or backward|38,839,292|201.653|61.072|
|641 include suffix selectively|38,820,500|184.199|61.260|
|1222 / 573 archived|39,243,222|165.783|59.139|
|642 compact tag|38,796,074|181.409|61.216|
|646 only E−2 backfill|38,947,828|178.462|61.109|
|647 only P+2 backfill|38,973,850|180.322|60.930|
|650 half index|39,300,325|171.832|61.529|

632–636 gate by distance or preceding bytes. 637–641 select width
by zero bytes within the prefix. 643–645 vary traversal. 648–649
keep a second backfill on longer advances. 651–653 combine a sparser
walk and/or half index. None wins overall. On the eight normalized
frames only, 650 saves 118,457 bytes and takes 71.441 vs 70.581 ms.
On the other eight medium frames it adds 158,269 bytes. Restrict
the smaller index to the existing normalized route for 654.

Compact slots store the zero-based position in 22 bits, a presence
bit and nine product bits immediately below the slot. With 17 or 18
slot bits, this yields at least 26 high product bits. Verifying 32
low input bits completes the key up to 56 bits because the multiplier
is odd. Both prior positions precede the next probe. Enforce the
contiguous one-shot 4 MiB restriction before using this shortcut.
A 17-bit table has 512 KiB of active entries. Vector capacity can stay
at 1 MiB when the worker previously processed an ordinary frame.

[1223](results/1223.csv) uses prefix-edge.exe Baseline next573.dll
probe1222.dll. All 5,184 cases passed source guard page, restoration
and modified checksum checks. 630 and 642 agreed byte for byte. The
first test never chose normalized routing, so [1227](results/1227.csv)
adds next654.dll as a fourth argument. The first normalized medium
frame supplies 90 boundary sizes, 85 actually normalized. Check
against 650 or 573 according to route, decode with 573 and reject a
modified checksum. These are input end guards and valid-stream tests,
not a full malformed-input security audit.

## 1224–1226 | Fixed encoder 654

Add -WalkFixed 654 for next654.dll, SHA-256
7bb4a55d7b2862a66e9bc7f5e9be17bae6c26b8813dea585b45a36b7b47356e7.
Use [prefix-full.cpp](prefix-full.cpp) with Baseline next573.dll
next654.dll for [1224](results/1224.csv). Use the FIFO pool and
timing scope of [1214](core-queue.md). No scheduler changes. Start
each layout with a warmup then alternate pairs. Check packed bytes
within each variant and require identical bytes on unchanged paths.
Every decoded frame matches the original. Cross-decode the final
pair and reject a modified checksum. The harness keeps packed
references for both encoders, and peak working set is process-wide.

The four sets went from 1,493,502,341 to 1,493,113,887 B. Only
medium changed, 237,087,576 to 236,699,122 B on 610 MB with 94/146
normalized frames. Peak working set 3,007.38 MiB. No speed inference
from the other three sets, which ran correctness only.

| Medium | Encode 573 / 654 ms | Wins | Decode 573 / 654 ms | Wins |
|---|---:|---:|---:|---:|
|One worker|1399.638 / 1446.151|1/4|549.979 / 566.999|0/4|
|20 default|205.889 / 178.347|10/10|66.232 / 65.309|6/10|

[1225](results/1225.csv) appends absolute System32 paths in
[manifest order](results/hold1225.csv). Twelve separate files, CPU 0,
eight pairs after warmup. Total size 28,346,625 to 28,294,834 B,
but five files grew. Sum of file medians 189.896 to 189.757 ms for
encode and 74.643 to 76.402 ms for decode. Peak 62.05 MiB.

[1226](results/1226.csv) uses System32 next573.dll next654.dll
--batch followed by [these 180 distinct DLL names](results/hold1226.csv).
Exclude previously used names and hashes. Concatenate in that order in
memory only. 392,692,208 B, 59/94 normalized. Size fell from 150,016,169
to 149,257,704 B. Peak 1,690.04 MiB. Treat both validation sets as
spent. They cover Windows binaries and cannot establish broad gains.

| Workers | Encode 573 / 654 ms | Wins | Decode 573 / 654 ms | Wins |
|---|---:|---:|---:|---:|
|20 default|136.066 / 116.761|10/10|42.764 / 43.042|5/10|
|14 physical|128.872 / 124.426|7/8|43.525 / 44.340|2/8|
|20 pinned|134.635 / 116.721|7/8|42.881 / 42.791|3/8|
|CPU 0|847.134 / 855.364|1/4|334.651 / 337.452|1/4|

## 1228 | Separate key length from active table size

Run [prefix-factor.cpp](prefix-factor.cpp) with Baseline next573.dll
probe1228.dll built like 1221. [Raw output](results/1228.csv).
Medium only. The thread-local selector is installed before timing.
All four experimental modes use the same nine-bit tag with presence
bit on normalized data. 656 retains the original width and capacity
and reproduced every byte of 573. 654 matched the fixed DLL lengths
from 1224. Verify restores on every trial and cross-read every final
stream with the original decoder. Peak harness working set 3,176.9 MiB.

| Method | Key / active KiB | Bytes | Encode ms 1 / 20 | Decode ms 1 / 20 |
|---|---|---:|---:|---:|
|573 archived|7 / 1024|237,087,576|1375.503 / 197.137|527.557 / 63.809|
|654|6 / 512|236,699,122|1379.661 / 174.459|541.381 / 63.032|
|655|7 / 512|240,687,268|1323.339 / 166.181|530.220 / 64.373|
|656|7 / 1024|237,087,576|1352.966 / 195.897|529.634 / 63.614|
|657|6 / 1024|233,493,270|1448.451 / 205.544|535.678 / 64.699|

At 20 workers halving the active table cuts time 15.12% with six
bytes and 15.17% with seven, each winning 10/10. Shortening the key
costs 4.98% at 512 KiB and 4.92% at 1 MiB while saving 3,988,146 and
3,594,306 bytes respectively. The table effect is smaller on CPU 0.
Changing capacity also changes collisions, subsequent probes and
encoded commands. Hardware cache traffic was not measured directly.

## Decision

Preserve 654 as a parallel research candidate and 573 as the reference.
654 has a repeatable gain with SMT on this laptop and a decode cost
on one worker. No direct extrapolation to a desktop with different
topology. Keep the Silesia gate frozen. Target the cost of the extra
short copies next. Count commands, literal runs, offsets and match
lengths on the exact 654 output. Separate time in match copying from
entropy decoding before adding another selection rule. Do not retune
on either held-out batch.
