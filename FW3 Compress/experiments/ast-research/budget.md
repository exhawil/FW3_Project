# Where the bits go, 1296–1305

Local i7-12700H. No desktop runs, installer updates, production edits,
competitor timing or Silesia retuning. Research adapter 659 remains the
control. The new formats are private and operate only on self-generated
data. They are incompatible with existing readers. For all runs, sizes
include in-frame tags, digest, metadata, tables and payload. As in the
other codec trials, the harness supplies the frame boundaries and
uncompressed sizes. No filesystem I/O is timed.

## 1296–1297 | Inspect actual 659 output

Read all four development sets in numbered order, 1,000 files and
610,000,000 bytes each. Compare every decoded byte. Parse the stored
frames, including raw blocks, normalization bitmaps and any suffixes.
The stock sequence reader tracks the initial FSE state widths, each
state transition except after the final command, extra bits and end
marker. Totals reconcile to every block and frame, including all
48,558,824 commands in 12,551 rows and all 1,493,113,887 bytes in
584 frames. The sum matches 1295. Fractional byte counts below are
bit allocations inside a shared byte stream.

| Set | Bytes | Largest relevant component |
|---|---:|---|
| Easy | 51,560,881 | Distance state and extra bits 25,840,025.75 |
| Medium | 236,699,122 | Literal payload 158,717,932 excluding header, tree and jumps |
| Hard | 594,851,986 | Sparse verbatim data 503,860,460 plus 2,373,156 record bytes |
| Random | 610,001,898 | Zero references, 13 wrapper bytes per frame |

124 hard frames use sparse references. Verify their gap data and
matches directly against input and collect joint bit widths for the
gap, length minus 12, distance minus 1, source and zigzag distance
delta. Absolute positions required 30.84 bits on average across the
three fields, distances 21.02 and delta distances 20.40, before any
tags or field boundaries. Of 263,684 records, 187,021 fit 11/6/14 bits.

## 1298–1300 | Smaller descriptors

Use the same landmarks, history, length threshold and checksum.
A field triple below means gap, length minus 12 and distance minus 1.
The long escape uses 9 bytes including tag 3. The old sparse tag 139
remains for zero records. The reader dispatches from wire tag 240+ID.

| ID | Layout before escape | Hard bytes saved |
|---|---|---:|
|1|6 bytes 16/9/22|785,157|
|2|4 bytes 11/6/14|935,105|
|3|3 bytes 6/5/11, 4 bytes 11/6/13, 5 bytes 13/7/18|1,228,980|
|4|2 bytes 7/7 and previous distance, then 4 and 5 as in 3|1,269,349|
|5|4 and 5 as in 3, then 6 bytes 16/8/22|1,205,425|
|6|5 bytes 13/7/19|1,000,712|

IDs 7–12 move records to a trailing array using the filtered path's
existing idle scratch buffer. The array costs 3 length bytes per
nonempty frame. Compare IDs 2,4,6,legacy,4,2 respectively. The last
two hash the whole output in a second pass. Validate every frame size
independently from 1297. All sizes agree.

**Discard 1298 and 1299 decode timings.** An equality check immediately
before decoding warmed only the control data. 1300 moved the comparison
after decode and ran all 14 cases in rotation, one warmup and five
measured rounds. Sum of per-frame medians on the 124 sparse frames,
encode/decode ms, CPU 0. Original 659 71.531/30.726, in-build control
71.955/30.649, ID 4 72.822/31.494, separated ID 8 71.235/31.615,
second-pass digest ID 11 71.326/40.826. A separate array did not
recover decode time. Keep the fused hash.

## 1301 | End-to-end hard set in RAM

All 146 frames including the 22 regular frames. FIFO dispatch, one
warmup per variant then five or ten balanced rotations. CPU 0 for one
worker and automatic placement for twenty. The 659 and in-build 900
controls must produce identical bytes. 904–906 use layouts 4–6.
Every decode must reproduce the original input. Cross-read 659 with
the new decoder, check unchanged frames for byte identity, and reject
altered digests. The other three sets each receive a verification pass
per variant. All 200 encode or decode passes checked. Reference buffers
are shared by the harness, so its process peak is not a per-codec peak.

| ID | Bytes | 1 encode ms | 1 decode ms | 20 encode ms | 20 decode ms |
|---|---:|---:|---:|---:|---:|
|659|594,851,986|151.529|72.345|44.955|42.714|
|900|594,851,986|144.649|69.844|42.919|42.553|
|904|593,582,637|149.132|69.970|42.701|42.643|
|905|593,646,561|150.102|70.124|43.224|42.568|
|906|593,851,274|151.775|69.575|43.098|42.465|

904 wins 9/10 parallel encodes vs 659 but 6/10 vs 900, and 5/10
parallel decodes vs 900. Single-worker encode wins only 2/5 vs 900.
The table gives medians of times. The checker also reports medians
of paired percentage differences. Build differences alone explain
much of the apparent gain. No speed win established.

## 1302–1303 | Boundaries and independent files

Check writes and reads ending at an inaccessible page, all six
primitive codecs, 187,500 field combinations and 117,638 truncated
records. For all 12 layouts exercise 252 complete synthetic frames and
3,171 rejection checks including truncation, checksum changes, count,
unknown tag, short output, old reader and invalid previous distance
or footer. The first synthetic zero runs sometimes selected the normal
entropy path, so the fixture uses 25-byte zero runs to cover sparse
markers. This is a targeted test, not exhaustive corruption coverage.

Freeze layout 4 before selecting the independent set. The manifest
excludes SHA-256 values from the previous hold manifests. Two NuGet
and four VSIX packages, read as opaque files with independent frame
boundaries, total 65,229,975 bytes. All six shrink, 17/18 frames use
new records. 61,073,418 to 61,053,350 bytes, just 0.033%. Sum of
frame medians over nine rotated CPU 0 rounds after warmup, 659
7.581/3.690 ms, 900 7.541/3.710, 904 7.769/3.724. Keep the candidate
for size research only.

## 1304–1305 | Separate the last unmatched byte

A standalone transcoder reuses the actual command sections and match
positions of 659. Extract the normalized frame, partition each literal
run, and write two independently decodable Huffman streams per compressed
block. Each stream stores two 24-bit lengths, its own table and payload
or raw/RLE data. Include all 12 length bytes even for an empty stream.
Use the existing internal method byte to signal the rule. No shared
external model, per-command tag or per-block best-of selection. The
decoder takes only the new bytes and destination, decodes commands,
interleaves the two literal streams, executes overlapping copies,
restores addresses if needed and checks XXH3. Verify the full original
after every decode. Leave trailing literals without a match in lane 0.
All 2,336 round trips passed. 1305 repeated mode 2 with identical sizes.

| Lane 1 rule | Bytes saved vs 659 | Smaller / 146 |
|---|---:|---:|
|Empty, fresh Huffman tables (0)|13,355|37|
|Whole runs of at most 1 byte (1)|295,983|146|
|At most 2 (13)|603,506|146|
|At most 4 (2)|480,671|146|
|At most 8 (14)|381,931|146|
|At most 16 (3)|339,004|144|
|At most 64 (4)|263,237|129|
|Following match at least 8 bytes (5)|−33,507|41|
|Following distance at most 4096 (6)|−2,174|55|
|First byte (7)|747,888|146|
|Last byte (8)|787,042|146|
|First four (9)|278,847|140|
|Last four (10)|360,562|146|
|Whole up to 4, otherwise first byte (11)|672,994|146|
|Whole up to 4, otherwise last byte (12)|737,830|146|

Mode 8 totals 235,912,080 bytes. Savings split 313,151 plain and
473,891 normalized. Of the 787,042 bytes, 773,687 are incremental
over the empty-lane control. The boundary byte is more predictive
than classifying entire runs by length, following length or distance.
This measures compressed size and correctness only. The scalar
transcoder performs a full initial compression and a second parse.
Do not time it as a new production codec or add its savings to 904
as though a combined build had run.

Next test direct emission of the final literal into a second stream
during sequence formation. Decode by consuming a suffix only for
nonempty literal runs, with no command-side tag. Compare against an
empty-lane version in the same binary. Require both worker counts,
fresh independent files and process peaks before considering adoption.

## Reproduce

Use the 948 pinned objects and lzbench sources. Build budget-reader.dll
with budget-build.ps1. The exact commands, sources, DLLs and results
are in FW3 Data/FW3 Compress/AST Bench/research1075/<ID>. Use the
lab<ID>.cmd compiler invocation from the matching snapshot. Run the
driver with Baseline and next659.dll followed by the extras below.
The mini build uses eg1299.cmd with LAB_MINI, StreamGate, ShortParser
573, WalkLab, WalkFixed 654, Segments and DecodeLoop 15. 1298 predates
the split variants and uses its own snapshot. Use only scratch paths
for generated files.

| ID | budget- driver | Extra arguments |
|---|---|---|
|1296|inventory|none|
|1297|shapes|none|
|1298|mini|encode1298.dll|
|1299|mini|encode1299.dll 7|
|1300|mini|encode1299.dll 0|
|1301|full|encode1299.dll|
|1302|edge|encode1299.dll|
|1303|real|encode1299.dll then paths in results/hold1303.csv order, verify their hashes|
|1304|runs|none|
|1305|runs|--edges|

For each ID, run py -B budget-check.py results/<ID>.csv with 1295
and the other prerequisite CSVs present. The historical 1298–1299
timings require their archived drivers to recreate the cache bias.
Use 1300 for comparisons.
