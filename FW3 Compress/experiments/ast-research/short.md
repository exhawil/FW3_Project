# Search cost and archive attribution, 1372–1392

Windows x64 i7-12700H. Release 1064 control (mode 0) and research
overrides to the same in-memory Tree path. No desktop runs, competitor
remeasurements, Silesia tuning, production changes or changes to 659.
Orbit 164 chooses its own matches with two indexes. 570 gives identical
serial output using relative distances on the 15-bit path. All short
experiments retain the 17-bit path of 164. Mode IDs are driver-local.

## 1383–1384 | How much search is ours?

Four development archives, 610,000,000 bytes in 1,000 files per class.
Count a byte once. Remove AST references first. Attribute the remainder
to the retained method, then assign Zstd-method input to actual search
calls by frame as in [1328](hprice-speed.md). On this build route 0
is our paired search. Route 1 is specialized upstream code. Route 2
is upstream fallback. In ORBIT_COVER only, routes 3 and 4 count
our 15 and 17-bit searches instead of the disabled literal probes.
Group 0 is retained Zstd-method data, 1 other retained methods, 2
unassigned work and 3 a separate ledger for methods 0–3 and references.
The last ledger's items count full engine bytes or outer record fields.
No index work or rejected search is added to file coverage. Mode 0
matches the original DLL bytewise and reconciles with 1319 and 1328.

| Input attributed once | 1064 | Orbit 570 |
|---|---:|---:|
|AST reference removal|64,655,005|64,655,005|
|FW3 paired|671,319,831|671,319,831|
|FW3 Orbit 15|0|430,856,882|
|FW3 Orbit 17|0|138,448,315|
|Modified upstream|430,856,882|0|
|Fallback|138,819,942|371,627|
|Other within Zstd method|216,227|216,227|
|LZ4|19,931,819|19,931,819|
|AST Store|1,114,200,294|1,114,200,294|

Count only the first four rows. Of 2,440,000,000 bytes the shares
are 30.163% and 53.495%. Excluding AST Store gives 55.512% and
98.452%. By class including Store, easy moves from 9.309% to 98.056%,
medium 95.677% to 99.918%, hard 15.666% to 16.006% and random 0% to 0%.
In Zstd-method frames alone 99.953% of research input went to our
searches. Such frames may still contain raw blocks. These figures
measure input coverage, not compression gains, CPU time, source
authorship or an independent end-to-end codec. Both use Zstd framing,
state, entropy coding and decoding with the existing FW3 overrides.
Standalone Match was absent here.

## 1372–1382 and 1385–1388 | Search cost

1372 counts probes at a match boundary and inside a literal gap.
Of 24,431,320 easy 15-bit probes, recent distances win 3.07% and
full hits 35.57%. Another 14.91% lack a usable short entry. Of all
probes 46.45% have a remaining short candidate, 38.75% fail its first
byte and 6.42% enter short selection before lookahead. Although 27.90%
of probes have equal valid long and short positions, fewer than 0.01%
of all probes retain that alias after the higher-priority tests.
At boundaries the first two tests settle over 70% of probes.

* 1373–1374 delay the short lookup or comparison, bypass invalid or
  duplicate candidates. 4128 is the eager specialization. 4129 and
  4132 cost 1.90% and 2.78% more than 570 in paired medians.
* 1375 tests byte tags in 8 KiB or a local position and fingerprint
  packed into the short table, converting it back on exit. All six
  lost in screening. 1378 combines the three failure tests with
  alternative short steps or direct-hit priority. No winner in screening.
* 1376–1377 use AVX2 in the compact translation unit for every mode.
  Count in 32 or 64 byte steps, with inline or shared continuations.
  Paired median changes vs 570 ranged from −0.46% to +0.64% on
  confirmation. No consistent win. 1379–1380 also check all eight
  vector counts up to a protected page with nine distances, every
  mismatch for lengths 0–260 and selected longer cases up to 128 KiB.
* 1381–1382 change the chain from table index to source address.
  Test unsigned range checks, floor-relative clamping and zero
  substitution for one or both indexes. 8226 and 8232 cost 1.49%
  and 0.87% more than 570 on paired medians. 8232 lost 9/12 parallel
  and 5/8 fresh-file comparisons against 570. Reject all new variants.

Median encode / restore in ms, whole memory archive. Single worker
pinned, 20 workers scheduled by Windows. Rotate order after warmup.
Different builds and system load prevent comparisons across rows.

| Run, input, workers × rounds | 0 | 164 | 570 | 8232 |
|---|---:|---:|---:|---:|
|1374 easy 1 × 6|634.249 / 228.649|665.668 / 229.291|641.424 / 228.657|—|
|1377 easy 1 × 6|680.092 / 243.978|717.383 / 250.126|688.844 / 244.944|—|
|1382 easy 1 × 6|658.788 / 242.394|702.070 / 243.920|685.852 / 248.303|693.540 / 243.467|
|1385 easy 20 × 12|88.915 / 79.571|94.041 / 79.051|90.582 / 79.265|93.546 / 77.631|
|1386 extra 1 × 8|88.927 / 38.916|90.426 / 38.446|92.854 / 39.306|91.028 / 37.903|

1386 uses 36 additional files, 51,822,546 bytes, excluding earlier
holdout hashes. Archive 10,862,800 vs 10,871,277 bytes for 0.
570 won four of eight paired trials against 0. This is exploratory.
Peak process memory includes the harness and prior buffers.

## 1389–1392 | Which bytes actually changed?

Parse the actual retained Zstd frames after restoration. Count raw,
RLE and compressed blocks. Decode literal headers to separate literal
and sequence sections, including their headers and tables. Read the
command count. Subtract regenerated literals and raw/RLE output from
the frame's input size to obtain bytes actually represented by matches.
This differs from match proposals. Group 4 in 1389–1392 records Zstd
structure, raw, RLE, literal and sequence sections in order. Column
matched holds reconstructed lengths (match bytes for structure), items
holds engine headers, literal headers or command counts as applicable.
Group 5 subdivides literals by direct, RLE, new or reused Huffman table.

Savings in bytes vs 1064. Only the three sections below changed in
aggregate size. Outer index, record fields, engine header, Store,
LZ4, Zstd structure and RLE totals all reconcile.

| Set | Zstd raw | Literals | Sequences | Whole archive |
|---|---:|---:|---:|---:|
|Easy|0|55,259|17,349|72,608|
|Medium|0|22,113|−861|21,252|
|Hard|16,384|−23,990|1,125|−6,481|
|Random|0|0|0|0|
|Sum|16,384|53,382|17,613|87,379|

The existing 164/570 savings came with 106,331 more bytes represented
by matches and 21,841 additional commands overall. No new size gains
from the speed variants. Match-finder coverage alone is not a rate
objective. ledger1391/1392.csv are keyed by class, record and frame,
then input, engine length, the five group 4 sizes, represented bytes,
command count and regenerated literal count. 3,214 frame pairs agree
in input length. Easy improves in 1,019 and loses in 172. Medium
improves in 42 and loses in 8. The initial ledger diagnostic counted
group 5 twice. The independent aggregate check detected this. Keep
the rejected files under first/ and use the corrected single-pass
snapshots only. All groups now match 1389/1390 exactly.

Hard has only two different frame sizes out of 127. One saves 28 bytes.
The other grows 6,509 bytes, with unchanged raw blocks and 7,678 fewer
bytes matched. Its literal section grows 7,694 bytes and the sequence
section shrinks 1,185 bytes. It issues 497 fewer commands. Next compare
the two parsers' matched intervals and missed offsets on all frames
with sparse matches, using this outlier for diagnosis only. Separate
skipped starts from stale or evicted entries before changing traversal.
Do not use a record ID, name or a measured output ratio for routing.

## Reproduction

Use the scratch path and Release library setup in [lead.md](lead.md).
Each AST Bench/research1075/ID contains the labID.cmd build and binary.
1372 uses orbit-short Baseline 1 0 1234 570. For orbit-run use Baseline,
width, rounds, mask and modes in short-check.py. Zero rounds screen
sizes only. Capture stderr for 1385 in moved1385.log. Use files1386.txt
after verifying hold1386.csv instead of Baseline for 1386. All restored
files checked bytewise. Serial research output equals 164. Parallel
output uses the logical payload checks in lead.md, allowing physical
offset changes. For 1379, 1380, 1387 and 1388 run orbit-guard with
4144, 4153, 8226 and 8232 respectively. Each runs 6,000 comparisons
with 164 including the full tables, commands and offsets. These are
bounded regression checks. The vector path requires a supporting CPU.

For 1383/1384, 1389/1390 and 1391/1392 use orbit-cover Baseline with
0 then 570. Save stderr separately for the final pair as ledgerID.csv.
Restore every file before attributing frames. Run py -B short-check.py
results/ID.csv with the earlier CSVs present. Keep production 1064 and
research 659 intact. No Silesia target claim.
