# Sequence costs and literal contexts

## Reproduction

Use the same 4 MiB in-memory development frames as 1188. Read each of
the four 610,000,000-byte sets by numbered filename. No Silesia inputs
or competitor measurements. No installed changes. All experiments here
run locally. The scripts use the existing x64 VS environment, little
endian layout and pinned Zstd sources and objects from the 948 build.
With the usual build-frontier.ps1 paths, add -Segments -StreamGate
-ShortParser 573 -SequenceLab for 1190/1191. Call the result sequence573.dll.
For 1192/1193 also pass -RankLab. Call that isolated DLL rank573.dll.
Compile the drivers with cl /O2 /MD /EHsc /std:c++20 /DNOMINMAX
/DBENCH_REMOVE_AOCL and include the scratch codecs.h directory,
lzbench/bench and lzbench/lz+entropy/zstd/lib. The source generation
scripts only alter files in the disposable scratch directory. Each
trial has copies of binaries, sources and exact build scripts in
AST Bench/research1075. Run each driver with arguments Baseline,
next573.dll (1184) and the appropriate experimental DLL.

| ID | Driver | Validate stdout saved as results/ID.csv with |
|---|---|---|
|1190|rep-path.cpp|rep-path.py|
|1191|literal-survey.cpp|literal-survey.py|
|1192|rank-trial.cpp|rank-trial.py|
|1193|rank-stream.cpp|rank-trial.py|

The first two drivers expose a thread-local callback between the
sequence builder and entropy coding. Each control stream must equal
the unchanged 573 DLL output. Decode each with the original 573 DLL
and compare every restored byte. Sizes include header, checksum,
filter map and compressed frame, with external frame boundaries as in
1188. 1192 onward requires a private decoder for the remapped literals.
Use only the self-generated data in this lab. Never install these DLLs.

## 1190 | Alternate legal offset paths

Hold literal and match lengths, source distances and both endpoint
repeat histories fixed in each Zstd block. Resolve zero-literal codes
with their shifted interpretation, including rep0 minus one. For each
step, try the explicit distance and all repeat codes naming the same
source. Merge identical histories, retaining minimum cost then minimum
edits. The search actually retained at most five states per step. Verify
each chosen distance again and the final history before entropy coding.
Mode 1 minimizes extra bits. Mode 2 adds a frozen symbol price using
log2((commands+16)/(frequency+0.5)), rounded with 1/64 bit precision.
Mode 3 uses the second price only at eligible explicit offsets, with
a three-command horizon and exact rejoin. These are offline diagnostics.
The final sizes are measured through actual entropy coding.

Out of 44,888,927 commands in the hook there were 33,325,272 explicit
offsets. Just 343,903 had an immediately available repeat code. Mode 1
changed 347,097 due to the alternate history. All 2,336 trials passed.

| Variant | Gross extra-bit savings in bytes | Actual saved bytes | Frames smaller / larger |
|---|---:|---:|---:|
|Minimum extra bits|274,002.125|136,018|303 / 8|
|Frozen entropy price|131,867.75|81,372|283 / 27|
|Three-command rejoin|116,551.625|69,305|282 / 28|

Mode 1 saved 53,488 / 81,808 / 722 / 0 bytes by set. Minimum extra bits
is not an upper bound on actual savings. The frozen model overprices
symbols rare in the original stream. Some sequences can be discarded
by the entropy coder in favor of a raw block. Further tuning these
legal code choices alone is low priority.

## 1191 | Which context carries useful information?

Observe 301,292,254 unmatched bytes before entropy coding, including
trailing literals. Keep the stream unchanged. For each byte use a
reversible permutation ranked by earlier counts within its context.
Refresh from prior blocks every fourth block within the same frame.
Compare per-block zero-order empirical entropy in byte equivalents.
These numbers exclude codebooks, finite code lengths and CPU cost.
No compression savings are claimed from the estimate itself.

| Context | Estimated byte reduction over untransformed literals |
|---|---:|
|Previous original byte, high nibble|1,171,333|
|Previous literal, high nibble|132,384|
|Previous original byte, low nibble|−1,093,603|
|Previous reference, high nibble|−2,249,905|
|First literal minus reference|−1,900,895|
|Literal position in run|−4,113,578|
|Position modulo 16|−5,232,903|

The previous original byte can be the last byte of a copied match.
It is available when the decoder starts each literal run. The previous
literal omits that information. No prediction from a previous distance
before the current block is read. All 584 control frames matched.

## 1192 | Learn on untouched matches, code only the remaining bytes

First pass collects the exact previous-byte and literal pairs for
pre-match literals in a 573 parse. Second pass ranks each literal in a
context selected by the previous original byte. Only this byte's rank
goes to the existing entropy encoder. Matches and trailing literals
are untouched. Use zero as the context at a block start. The private
inverse restores the literals after copying them to their destination
and before executing the following match, including split buffer tails.
Thus the decoder has the preceding unfiltered byte in the current
coding domain. The original address inverse and checksum still run.
The rank dictionary comes entirely from the compressed frame.

Store one mode byte per frame. With partial tables also store a global
256-byte permutation. Fill each row with its K most frequent symbols
and then unused symbols in global order. The full 256-entry tables
omit the global permutation. Frames routed to sparse mode get just the
mode byte. All 2,468 private driver trials passed (584 control frames
plus 314 x 6 coded variants). Raw control sizes without the extra
mode byte match 1190. A model costs its full prefix even if it loses.

| Row count x K | Prefix bytes | Easy saved | Medium saved | Hard saved | Total saved |
|---|---:|---:|---:|---:|---:|
|16 x 16|513|425,524|3,139,651|−17,475|3,547,554|
|16 x 256|4,097|140,139|4,115,532|−98,271|4,157,254|
|256 x 16|4,353|908,723|9,942,043|−95,562|10,755,058|
|256 x 256|65,537|−7,716,513|4,892,903|−1,430,966|−4,254,722|
|64 x 32|2,305|676,442|7,527,008|−56,372|8,146,932|
|256 x 4|1,281|695,868|6,734,128|−31,368|7,398,482|

The random set cost 146 extra bytes for all variants. Mode 3 improved
all 146 medium frames, 134 of 146 easy frames and zero hard frames.
On the medium set, the control took 3279.56 / 1442.11 ms, while mode
3 took 9281.35 / 2506.78 ms including 4033.18 ms for training.
Local one-rotation sums with a diagnostic DLL and callbacks are
directional. No claim of a speed win. The cost of rebuilding the
parse motivated a single-pass version.

## 1193 | Single-pass training

Rank-stream.cpp reuses the 1192 implementation. For 1 and 4, collect
the model only on the first block that reaches the hook and immediately
encode that same block. For the other methods sample 1 KiB windows at
equal intervals over the original frame before compression. Raw samples
can include bytes that the parser later replaces with a match and use
the original address representation. The decoder has no hidden training
inputs. Partial sorting of K symbols gives the same total-order ranking
as a full sort. All model preparation is timed in encode_us. train_us
is zero because there is no separate training parse. Validate the
same complete matrix as 1192. All 2,468 frames round-tripped.

| Mode | Rows x K | Training | Medium saved B | All saved B | All enc / dec ms |
|---|---|---|---:|---:|---:|
|0|None|Control|−146|−584|4971.96 / 2080.36|
|1|256 x 16|First block|741,095|123,649|6618.33 / 3907.57|
|2|256 x 16|32 KiB|2,653,285|2,200,111|6689.14 / 3965.10|
|3|256 x 16|256 KiB|5,869,028|5,871,535|6601.22 / 3819.79|
|4|64 x 32|First block|−137,096|−604,046|6376.07 / 3270.01|
|5|64 x 32|64 KiB|3,024,423|2,837,672|6376.47 / 3093.37|
|6|256 x 4|64 KiB|2,989,901|2,935,712|6536.03 / 3748.09|

Savings are relative to 573 without the one-byte lab wrapper. For
mode 3, easy saved 124,344 B, hard grew by 121,691 B, random grew by
146 B. 135/146 medium frames improved. In the transformed subset
92/94 improved, saving 4,776,340 B. This ranks actual outputs and
leaves no size or CPU budget for a runtime trial of multiple encoders.
The first-block estimate proved too weak. Separate, unpinned laptop
timings vary, so validate by rotating the methods against the original
DLL within a single process.

## 1194 | Held-out local files on CPU 0

Build rank-validation.cpp with the same flags. Arguments are
next573.dll rank573.dll followed by the five files in order. See
hold1194.csv in the 1194 build archive for input SHA-256. File 0 is
the .NET 8.0.34 reference XML under Microsoft.NETCore.App.Ref/ref/net8.0,
file 1 is in Windows/Fonts, 2–4 in Windows/System32. No input copies
or compressed content in results. Save stdout as results/1194.csv,
analyze with rank-validation.py. Test original 573, 1192 mode 3 and
1193 mode 3. One warmup, six timed rotations per frame, all 420
outputs verified. Sum per-frame medians. The two-pass time includes
the initial training compression. No separate digest, wrapper or table
is needed beyond bytes counted here. The existing 573 outer checksum
remains active. Timings do not include file I/O or byte verification.

| File | Raw B | 573 B | Two-pass B | Single-pass B |
|---|---:|---:|---:|---:|
|System.Runtime.xml|7,487,681|615,288|611,981|616,769|
|HBATANG.TTF|32,361,044|16,564,582|16,246,212|16,409,426|
|korwbrkr.lex|12,023,100|4,723,790|4,621,481|4,673,209|
|ntoskrnl.exe|13,151,736|7,169,918|6,664,793|6,786,591|
|twinui.pcshell.dll|10,362,880|3,847,920|3,647,388|3,728,596|

| Method | Total B | Encode ms | Decode ms |
|---|---:|---:|---:|
|573|32,921,498|170.706|57.524|
|Full training|31,791,855|424.789|110.610|
|256 KiB sampling|32,214,591|220.158|110.722|

## Decision

This is a measurable size gain on separate inputs. Training from a
sample avoids the second parse but still costs 28.97% encode time
and 92.48% decode time on the validation set. The 64 KiB inverse
map has a serial lookup dependency on each previously restored byte.
This is a candidate explanation for decoder cost. No isolated timing
yet attributes that whole cost to the dependency. The MSVC driver,
diagnostic DLL callbacks and map setup all contribute. These are
trusted-input research binaries, not safe general file decoders.
Peak memory has not been benchmarked for this diagnostic. Keep 573,
548 and the installed 1064 unchanged. No new Silesia run.

Next isolate the decoder with a matched identity permutation, table
setup alone, and inverse mapping only at literal-run starts. To test
a prefix-only model, map the most likely bytes onto the global literal
alphabet rather than leaving two incompatible distributions. Cover the
split literal buffer and tail cases. Require a much smaller decode
penalty before pursuing denser models. Recheck on fresh files, treating
the 1194 inputs as spent.
