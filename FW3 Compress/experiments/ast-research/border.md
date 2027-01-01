# Direct literal suffix streams, 1306–1315

Decision: retain 659. A separate stream for the last byte before a
match saves space on all 146 medium frames but costs time on both
operations. The faster decoder recovers a substantial part of the
regression. The extra writes and reads per nonempty literal run
remain expensive. No production, Silesia, desktop or competitor
changes. These are private trusted-data experiments on an i7-12700H.

## Going from a transcoder to the engine

[1305](budget.md) first encoded the input, decoded its command
stream, then created two new literal streams. Here the active parser
emits both in a single pass. Keep the full original literal length
in each command for offset semantics. Retract the literal cursor by
one when a run is nonempty and write that byte to the side buffer.
Trailing unmatched bytes go to the main stream. Both streams carry
two 24-bit lengths each. Charge all tables, raw/RLE escapes, frame
metadata, filter map and checksum. The outer framing and block sizes
are supplied by the same harness as for 659.

181 denotes the empty-side control and 182 the actual split. No
per-command tag. A decoder uses the embedded type, decodes each stream
into a bounded buffer and consumes the side byte **before** copying
the match. A match can reference that byte immediately. Never use
a split reader for a legacy method. Reader selection in the diagnostic
DLL changes implementation only. Unmodified 659 rejects custom frames.
The encoder retains 139 for sparse data. Use the 1309 build for tiny
inputs below 4096 bytes, where the original stock path is required.
Earlier prototypes were scoped to the full development frames.

## 1306 | Reconcile sizes against 659

All four inputs were read by numbered filename, 1,000 files each,
610,000,000 bytes per set. 584 frames, 4 MiB each except the tails.
The in-build control is byte-identical to 659. Decode and compare
every byte, cross-read the original frames and reject bad checksums.

| Set | 659 | Empty side | Split | Saved vs 659 |
|---|---:|---:|---:|---:|
|Easy|51,560,881|51,602,290|51,582,880|−21,999|
|Medium|236,699,122|236,685,087|235,911,400|787,722|
|Hard|594,851,986|594,847,546|594,845,855|6,131|
|Random|610,001,898|610,001,898|610,001,898|0|

The medium gain relative to the empty side is 773,687 bytes.
Fresh tables also change decisions. Do not assign the full difference
to suffix coding. 1315 compares the actual block lengths with the
1305 transcoder over 6,287 blocks. Only frame 92 differs. Block 10
changes from raw 40,963 to compressed 40,284 bytes including header.
Block 11 changes from 16,309 to 16,308. This accounts for the entire
680-byte discrepancy.

## 1307–1311 | Cost and speed recovery

1307 uses one common DLL for 910 (legacy), 911 (fresh two-stream
coder with empty side) and 912 (suffix splitting). The unmodified
659 DLL is also measured. Medium in RAM, warmup then four rotated
rounds with CPU 0 and eight with 20 automatically placed workers.
Single-worker medians were 1,317.139/495.490 ms for 659 and
1,411.897/598.863 for 912. Compared to 659, 911's median paired time
changes were +2.52% encode and +1.34% decode. 910 alone cost 4.83%
more encode time. The decoder split was the clearest regression.

1308 removes a conditional from the parser. The extra slot at the
side cursor can be written speculatively for an empty literal run.
Increment only for nonempty runs. Check the same compressed bytes
as 912 over all 584 frames with four decoder variants. Screen every
fourth medium frame (37), CPU 0, five rounds after warmup. Sum of
frame median decode times in ms: 659 119.082, 912 145.766, kernel 1
127.488, kernel 2 143.193, kernel 3 128.158.

Kernel 1 always writes to the destination at the end of the main
literal prefix. On an empty run the match immediately replaces
this speculative byte. The side buffer has a zero sentinel. Check
the next side cursor before committing and require exact consumption.
Kernel 2 retains the conditional store. Kernel 3 moves the exhaustion
test after the store.

1309 tries checking once per block, bounding the number of commands
and initializing every reachable spare side byte. The final cursor
must still match. The same 37 frames with six rounds gave kernel 1
127.242 ms, kernel 4 with block checks 127.590, kernel 5 additionally
skipping short speculative main copies 146.867 and kernel 6 computing
presence from the length table early 127.504. Keep 1 (921). There is
no evidence to justify moving the bounds check. The build also keeps
the original stock tiny-frame path.

1311 compares all 146 medium frames with the same three adapters in
one process. One warmup, six balanced rounds at CPU 0 and nine with
20 workers. Each row gives median elapsed milliseconds, including
the queue, excluding file reads and post-run comparisons. Verify all
restored bytes after each pass. Check the same frame sizes for 912
and 921. Do not combine timings from different screens.

| Adapter | 1 encode | 1 decode | 20 encode | 20 decode |
|---|---:|---:|---:|---:|
|659|1,331.920|496.035|176.083|66.260|
|912|1,392.931|599.135|190.198|73.305|
|921|1,418.558|526.718|185.276|70.000|

Median paired differences for 921 vs 659 are +6.76%, +6.22%, +7.26%,
+3.05% respectively. The medians of paired differences and the ratios
of the table medians measure different things. Decode vs 912 wins
6/6 single and 6/9 parallel pairs. Encoding did not recover on the full
set. Thread and code placement effects are material.

## Controls, negative tests and independent inputs

- 1310. Guarded pages, 264 combinations of length and pattern, including
  156 private split frames and 26 normalized frames. Kernels 1/4/5/6
  restore every byte and reject 3,168 digest, truncated input and
  short-output cases. Tiny and sparse outputs equal 659.
- 1312. Freeze kernel 1 before collecting four DLLs, a Windows Forms
  XML file and four MSVC libraries with hashes absent from earlier
  hold manifests. Each file starts its own frame history. Six rotated
  CPU 0 rounds after warmup. Sum of file medians for 659 70.000/25.548
  ms, 912 73.118/30.556 and 921 72.709/27.275. Output drops from
  9,669,966 to 9,638,139 bytes. Eight files shrink and the XML grows
  by 634 bytes. Do not use the holdout to fit a routing threshold.
- 1313. One separate verified process per cell, medium, with common
  input, output and packed buffers and one DLL. Peak working set /
  peak commit MiB for 659, 912, 921 respectively. One worker:
  1831.52/1830.64, 1831.96/1831.17, 1831.94/1831.14. Twenty workers:
  1934.55/1938.52, 1937.86/1942.61, 1932.88/1942.27. The working set
  varies with residency. 921 added 3.75 MiB peak commit at 20 workers.
- 1314. Four ordinary and four normalized medium frames, seven readers.
  Vary all four lengths, replace the side section with raw data of
  lengths zero, one short and one long while retaining the commands.
  Reject all 392 invalid inputs. Restore both the correct raw side
  rewrite and the original stream on the same context, 112 successful
  decodes. This does not establish safety on arbitrary untrusted data.

## Reproduction

Use the pinned 948 lzbench objects and the 659 control, as in
[the prior study](budget.md). Snapshots under FW3 Data/FW3 Compress/
AST Bench/research1075/<ID> include exact lab<ID>.cmd compiler lines,
br<build>.cmd adapter commands, binaries, scripts and results. Only
write generated C/C++ files to the disposable scratch directory.
Use the corresponding snapshot of border-build.ps1 for each build.
1306 uses no extra define, 1308 and 1309 use /DBORDER_DIRECT.
The generator derives the private codec from pinned sources and
decoder loop 15. Never install these DLLs or mix the research tags
with standard Zstd input.

All drivers except peak take Baseline and next659.dll first. Save stdout
as results/<ID>.csv and run py -B border-check.py results/<ID>.csv.
Keep results 1295, 1304, 1305 and 1306 alongside the data.

| ID | border- driver | Remaining arguments |
|---|---|---|
|1306|check|border1306.dll|
|1307|full|border1306.dll|
|1308|kernels|border1308.dll border1306.dll|
|1309|screen|border1309.dll border1306.dll|
|1310|edge|border1309.dll|
|1311|confirm|border1309.dll border1306.dll|
|1312|confirm|as 1311 then paths in hold1312.csv order, verify hashes first|
|1313|peak|Baseline, single DLL, adapter ID and worker count, prepend workers,mode,packed,working,commit once|
|1314|corrupt|border1309.dll, link budget-reader.lib|
|1315|audit|border1309.dll, link budget-reader.lib|

Next prioritize work per block over an extra dependent load and
store per match. The raw fallback at frame 92 is a reason to inspect
Huffman detection and table reuse costs across all blocks with the
unchanged decoder. Do not specialize the new policy to this frame.
