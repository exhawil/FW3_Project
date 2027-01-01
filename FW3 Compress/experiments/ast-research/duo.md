# Post-parse pair dictionary, 1445–1449

Local i7-12700H, Windows x64. Research only, trusted data and private
methods. No changes to the pinned sources, production or installed
reader, desktop, Silesia or competitor measurements. Use the existing
610,000,000-byte medium set in numbered order, 146 in-memory frames
of 4 MiB or less. The harness supplies frame boundaries. Count
headers, address maps, checksums, raw blocks, command bytes, both
literal streams, Huffman tables and the complete dictionary.

## 1445. Change the number of symbols

Unlike [pair permutations](pair-lab.md) the encoder collapses a
frequent pair to one symbol. It learns on the literal stream left
after the LZ parser. Pairs may cross literal-run boundaries within
a compressed block. The decoder expands all tokens before executing
the original commands. It needs no previous output to expand a pair.
For K pairs, free K+1 of the least-used byte values. Assign K to
the dictionary and use the remaining value as an escape. Encode
escaped original bytes as a separate Huffman stream with its own
raw and RLE fallback. Each stream costs six length bytes per block.
Store K, the escape and K triples of code and two bytes. The decoder
only needs the resulting bytes and the common destination size.

Measure a complete transcoder first. Keep 659's actual commands,
block boundaries, normalization and raw fallback decisions. Score
overlapping pair counts in the whole frame then greedily consume
non-overlapping pairs. Methods 1–5 use the highest counts, 6–10
use count times (log2(pair count × literal count / product of the
two byte counts) − 1.442695). The latter is a heuristic, not a
guarantee of savings. The empty model reproduces 1304 mode 0 plus
one byte per frame. All 1,606 decodes match the original bytes.

|Pairs|By count, bytes saved|By score, bytes saved|
|---:|---:|---:|
|0|13,209|13,209|
|8|1,768,997|2,146,650|
|16|2,704,218|3,191,364|
|32|3,785,025|4,297,879|
|64|4,527,145|5,120,825|
|128|4,910,974|5,696,180|

All ten nonempty models improve all 146 frames vs 659. Mode 10
costs 56,356 model bytes and 75,348 length bytes. It emits 23,062,131
pair tokens and 35,373,166 escaped bytes. Its 231,002,942-byte total
is a measured size with full-frame training. It is not a timed
one-pass engine result.

## 1446. Can expansion avoid one branch per symbol?

A 65,536-entry tokenization table selects the next length and side
count. Decode groups of eight, adding two independent small prefix
counts and writing the low word even for a single byte. The next
symbol overwrites the high byte. Bound the destination for two bytes
per token and allow eight sentinel reads on the side. 584 decodes,
all previous frame sizes, pair and escape counts reproduced. In two
separate diagnostic sweeps mode 10 decode sums were 1,864.3 and
1,383.7 ms. The empty control changed from 1,301.5 to 1,385.4 ms.
Mode 0 encode rose from 586.2 to 1,204.5 ms, so the table did not
justify its cost. The transcoder includes a checked scalar command
replayer. Its timing excludes the original encode and extraction.
Do not compare its absolute speeds to the in-engine harness.

## 1447. Single-pass integration

Inject the token stage between actual parsing and entropy coding
in the experimental DLL. Use 64 entries to bound escape traffic.
A 193-byte trailer contains the escape and 64 triples. The tag is
214 rather than the transcoder's 213. The two layouts cannot be
interchanged. Keep the normal decoder loop with reconstructed
literals in dedicated storage. Use an integer approximation to
the score and keep the largest positive candidates in a min heap.
Unused slots retain reserved code points. Mode 911 uses only the
first literal block. Mode 912 samples 1 KiB at intervals over
the raw frame with step max(1024, floor(frame size / 128)). This
includes material later copied by the matcher. Both train once per
frame. No pre-parse and no user selection. Modes are test controls.

Rotate four encoders including the unchanged adapter and a disabled
control in the study DLL. Warm up once, then time four passes pinned
to CPU 0 and eight on 20 workers. Include model building, checksums,
address conversion and the queue barriers. Verify all 8,176 frame
restores and deterministic output for each active run. At warmup
also read the prior stream through the study decoder. Require rejection
of duplicate dictionary symbols, missing trailers and changed checksums.
Harness peak 2,526.65 MiB including shared input, outputs and references.

|Encoder|Bytes|Smaller frames|1 worker enc / dec ms|20 workers enc / dec ms|
|---|---:|---:|---:|---:|
|659|236,699,122|0|1435.019 / 497.405|166.132 / 60.290|
|910 disabled|236,699,122|0|1341.381 / 491.075|166.068 / 60.287|
|911 first block|233,552,135|120|1710.458 / 782.827|209.802 / 82.046|
|912 spread sample|232,920,313|146|1724.481 / 730.273|211.541 / 78.866|

912 saves 3,778,809 bytes (1.60%) but loses every encode and
decode pair vs 659. The median paired penalties are +19.97% /
+46.66% at one worker and +28.38% / +30.15% at twenty. No promotion.
The offline and direct variants also differ in scoring, block
fallback decisions and training domain. Do not attribute their size
gap solely to training length.

## 1448. Isolate decoder dependencies

Use the original 1447 DLL in mode 912 for every frame. Compare all
readers in a single new DLL on those exact streams. Kernel 0 is the
original group of eight. Kernels 1–4 put escape and pair increments
in separate bytes of the precomputed dictionary so one shift
supplies both. Process 1, 2, 4 or 8 tokens per group. In 5–7
branch on an escape in groups of 1, 4 or 8. All include model setup
and the final checksum. The header and compressed bytes do not change.

|Kernel|Single decode ms|20-worker decode ms|
|---|---:|---:|
|0|729.989|76.326|
|1|807.267|85.204|
|2|631.463|71.700|
|3|612.145|68.240|
|4|600.250|68.072|
|5|803.005|83.216|
|6|716.112|74.662|
|7|693.505|72.705|

Kernel 4 wins all four and six paired passes vs 0. Median paired
time changes −18.00% and −11.40%. 14,016 timed and warmup frame
checks plus 1,168 checksum rejection cases. Whole harness peak
2,107.88 MiB. No contemporary 659 control in this specific run.
The gain is relative to the new pair decoder.

## 1449. Separate files

24 fresh files, 18,626,598 bytes. Exclude every hash already seen
in earlier numbered hold manifests. Each starts its own frame.
Decode 659 and the same 912 payload through the original and kernel
4 readers, one warmup then six rotated trials pinned to CPU 0.
504 frame restores pass. The size falls from 3,619,023 to 3,559,657
bytes. All 12 DLLs shrink, only two of 12 headers do. Sums of file
decode medians 9.1524 / 11.9870 / 10.5940 ms. The new reader is
faster than the original pair decoder but still slower than 659.
Keep this a private experiment. Do not optimize on these files.

Next isolate the extra literal passes and escape cost. Test direct
pair expansion inside a private Huffman lookup on **development**
blocks. A single token may emit one or two bytes, so the four input
lanes will need their own output bounds. Include the cost of any
new lengths and table material. Compare with the exact kernel 4
decoder, then with 659. Avoid retraining another rank permutation.

## Reproduction

Use the same scratch and snapshot locations as [1438](lead-study.md).
1445 and 1446 use budget-reader.dll from the pinned 948 tools. Build
with labID.cmd and run duo.exe with Baseline and next659.dll. 1446
defines DUO_FAST. Check with duo-check.py and results/ID.csv, keeping
1304 and 1445 available. Use duo-full-check.py for 1447–1449.
Create the duoID scratch subdirectory containing the original codecs.h
before running brID.cmd for 1447 or 1448. Copy duoID/duo.dll to
duoID.dll. Use the corresponding archived sources and labID.cmd.

* 1447 runs border-full with DUO_STUDY, Baseline, next659.dll and
  duo1447.dll. IDs 910–912 here refer only to this study.
* 1448 runs duo-read with Baseline, duo1447.dll and duo1448.dll.
  The latter defines DUO_KERNELS.
* 1449 runs duo-fresh with next659.dll, duo1447.dll, duo1448.dll
  and the verified hold1449.csv paths in manifest order. The
  manifest was selected using orbit-hold.ps1.
