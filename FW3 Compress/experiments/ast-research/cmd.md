# Conditional coding for match commands

1502–1514. Private research, local i7-12700H CPU 0, resident inputs,
4 MiB frame boundaries supplied by the harness. Start with [1489 and
its byte inventory](quarter.md). Keep the match decisions, literal
sections, checksums and reversible transforms unchanged. No desktop
or Silesia work, baseline retiming of competitors, installation or
changes to production. The new command representation is implemented
here with table-based ANS. It retains the Zstd length buckets.
The reader still uses Zstd for standard literal blocks. These results
measure a transcoder, not a direct encoder or the installed archive UI.

## 1502. What predicts the next symbol?

[cmd-parts.hpp](cmd-parts.hpp) extracts 48,295,034 commands in
11,875 sections from 584 frames. Verify byte restoration with 1489,
then check positions, lengths, copy sources and exact command bytes
against the 1500 inventory. Sparse frames have no such sections.
Use separate histograms in each section. The following in-sample
entropy reductions in bytes do not charge headers or finite precision.

|Condition and target|Easy|Medium|
|---|---:|---:|
|Previous literal bucket → current literal bucket|124,367|401,207|
|Previous distance class → current distance class|199,210|552,779|
|Current literal bucket → match length|274,441|853,615|
|Current literal bucket → distance|516,946|1,401,833|
|Literal and match buckets → distance|750,768|1,913,069|
|Distance class → literal length|325,287|1,163,891|
|Low four distance bits vs uniform|49,160|541,059|

Classes use literal length 0/1/2/3+, match bucket cuts at 2, 4 and
8, distance bit cuts at 2, 8 and 14. Distance rank uses the last
three actual distances, initially 1,4,8. Values 1–3 reference those
registers and an explicit distance uses d+3. Store log2 rank rounded
down and append the remaining bits verbatim. Initial history simply
shifts, including duplicates. Current-command correlation allows a
decoder to select a model without waiting on another distance.

## 1503–1505. Real command wires

[cmd-state.hpp](cmd-state.hpp) builds one literal length model, one
or two match length models, and one, two or four distance models.
All tables use the same state range. An incoming state remains valid
when the model changes. Three state transitions and the unmodeled
bits share a backwards stack. Each nonempty section carries a
two-byte count, three two-byte initial states, positive Exp-Golomb
codes for frequency plus one, stack payload and end marker. Empty
sections cost two bytes. Decode every generated section and compare
each literal length, distance and match length to the source.

1503 uses log 9 except modes 8 and 9 (8 and 10). Modes 0–3 toggle
match and distance context on literal length zero. Modes 4–5 use four
distance contexts from zero gap and match bucket at least 4. Modes
6–7 use four literal classes instead. Odd modes below 8 split match
lengths too. 8 and 9 use the same contexts as 3. The best medium
setting still adds 105,309 bytes. The optimistic column ignores
signaling and decoder history dependencies. Do not use it as a result.

1504 instruments ideal entropy, normalized entropy, header and tail
bits. Modes 0–2 repeat 1503 modes 0/3/7 exactly. Modes 3–5 update
history by moving a hit to the front without inserting duplicates.
Modes 6–7 use that last configuration at logs 8 and 10. Medium mode
6 saves 62,260 bytes despite a 674,120-byte gap between normalized
cost and remaining actual output, including end markers. Do not
interpret instrumentation as throughput.

1505 holds all probabilities, headers and tails fixed. Mode 0
reproduces 1504 mode 6. Mode 1 assigns transition ordinals within
each symbol by ascending state index instead of insertion order.
Modes 2–4 retain ascending ordinals and use a different odd step,
contiguous placement, or bit-reversed placement. Modes 5–9 repeat
with log 9. Changing the order fixes most of the loss.

|log 8 placement|Easy delta B|Medium delta B|Medium residual B|
|---|---:|---:|---:|
|Insertion order|+212,301|−62,260|674,120|
|Sorted, same spread|−125,180|−711,211|25,169|
|Sorted, alternative step|−124,203|−703,940|32,440|
|Contiguous|+44,783|−369,856|366,524|
|Bit reversed and sorted|−133,482|−724,405|11,975|

1506 joins adjacent sections subject to a maximum of 43,690 commands.
Count two bytes per original section and three length bytes per
group in addition to the coded group. For spans 1/2/4/8/64 test
configs 29 log 8, 29 log 9 and 21 log 9. Then compare log 8 and 9
with target counts 4096/8192/12288/16384/24576. Keep an oversize
individual section intact. Span two with 21 log 9 saves 179,023 on
easy but only 20,322 on medium. Span eight at 29 log 8 grows medium
by 477,981. Prefer independent sections, no grouping metadata.

## 1507–1512. Complete frames and independent files

[cmd-frame.cpp](cmd-frame.cpp) replaces whole command sections and
updates each block length. Private tag 220 replaces 218, 221 replaces
175. Leave sparse 139 unchanged. The new decoder gets only the
packet and output size. It reconstructs all matches including overlap,
inverts the frame transform, checks XXH3 and compares every byte to
the original. It terminates any standard literal block with a zero
sequence count to use the stock block API and maintain Huffman table
history. Unchanged frames pass the 1489 check. This experiment uses
a deprecated block API in the isolated driver. No release dependency
is changed. Tags are local to this study.

|Set|1489 B|Candidate B|Delta B|Smaller / larger|
|---|---:|---:|---:|---:|
|Easy|51,287,850|51,154,368|−133,482|123 / 23|
|Medium|231,380,889|230,656,484|−724,405|146 / 0|
|Hard|594,851,986|594,858,731|+6,745|4 / 18|
|Random|610,001,898|610,001,898|0|0 / 0|
|Total|1,487,522,623|1,486,671,481|−851,142|273 / 41|

Both command wires have identical lengths for every frame.
The best column in the CSV is only the minimum of two encodings.
No production policy selects it. 1507 has one warmup and three
alternating comparisons. 1508 rotates five decoders, one warmup and
five measurements. Times are sums of per-frame medians in ms.
Rows below exclude sparse frames. Only compare within a run.

|1508|1489|Separate commands|Fused|Fused with short copies|One bit window|
|---|---:|---:|---:|---:|---:|
|Easy|214.317|396.047|447.888|379.752|333.224|
|Medium|510.127|1045.305|1128.660|857.319|749.715|

The short path checks source and destination bounds before padded
16-byte copies. One window reads transitions and bypass bits from
one 64-bit load when at most 56 bits are needed. A longer combination
loads the tail separately. This saved 28.28% vs separate execution
on medium, still 46.97% slower than 1489.

1509 freezes the 1508 implementation, selects 62 additional local
files outside prior hold manifests, and checks their hashes. The 64
frames total 87,923,280 bytes. 60 shrink and four grow. Total
21,573,262 to 21,493,012 bytes (−80,250). DLL −12,829, EXE −15,052,
headers −4,183, libraries −29,017, TTF −19,299, two JPEGs +130.
The 1489 and one-window sums are 48.126 and 70.461 ms. This is a
local panel. No claim about Silesia or the later reordered stream.

1511 delays match and distance transitions relative to literal
transitions by one command. Read the first literal transition in the
preamble, then use the already known literal symbol to select match
and distance tables in parallel with the following literal lookup.
Check the last literal state and skip its nonexistent extra transition.
Private tags 222/223. One warmup and three rotated comparisons.

|1511|1489|One window|Lookahead|Lookahead wins vs one window|
|---|---:|---:|---:|---:|
|Easy|208.013|322.471|307.960|142 / 146|
|Medium|498.802|744.880|709.839|144 / 146|

1507, 1508 and 1511 each reject 942 digest changes, truncations or
wrong methods in total. 1509 rejects 192. [cmd-guard.cpp](cmd-guard.cpp)
in 1510 and 1512 checks both schedules separately at protected pages.
Each run covers 130,816 transitions in binary tables, 2,048 restores
including synthetic field extremes, 6,136 required failures and
4,088 mutation probes. Mutations exercise bounded decoding and are
not required to fail without a checksum. These are trusted-input
research paths. Additional validation would be required for release.

## 1513–1514. Separate the decode phases again

1513 alternates the fused lookahead decoder and a separate decode
into an array of 20-byte diagnostic records followed by execution.
Each timed phase has a clock read per section. Four measured passes
after one warmup. Medians of the sums by trial in ms. Unlisted
overheads include block headers, raw blocks and trailing literals.
Medians of components need not sum to the total.

|Set and method|Total|Literals|Commands|Copy|Inverse|Digest|
|---|---:|---:|---:|---:|---:|---:|
|Easy fused|305.001|20.940|269.056|included|0.008|14.094|
|Easy separated|275.467|21.058|123.284|116.297|0.007|13.514|
|Medium fused|707.709|145.397|478.243|included|67.354|15.667|
|Medium separated|667.618|142.587|273.645|167.382|67.855|15.548|

1514 removes phase clocks. Eight rotated readers on the same input,
one warmup and four measurements per frame. The 1489 control uses
the original frame and all others read 222/223. 12,560 byte-verified
restores across 314 eligible frames. Sums of frame medians in ms.

|Mode|Execution|Easy|Medium|Hard regular only|
|---|---|---:|---:|---:|
|0|1489|206.896|497.687|8.315|
|1|Lookahead fused|303.947|707.395|13.373|
|2|Whole block, 20-byte records|280.608|669.219|13.041|
|3|Whole block, 12-byte triples|279.451|670.110|13.028|
|4|32 triples|322.398|770.093|13.679|
|5|128 triples|318.671|757.270|13.645|
|6|512 triples|316.389|753.742|13.479|
|7|2048 triples|316.257|752.323|13.480|

Prefer mode 3 for the next prototype. Maximum command scratch falls
from 873,800 to 524,280 bytes by construction. The study driver
allocates both arrays so this is not a process peak reduction.
Mode 3 wins 144/146 easy and 146/146 medium pairs against fusion.
It still costs 35.07% and 34.64% more than 1489. The smaller batches
add tests inside the serial decoder and fail to recover time. Avoid
another batch-size sweep. Next split the transition chain itself,
for example interleave two independent state triples and preserve
the original distance order when expanding. Test independent files
again after freezing the next wire. A direct encoder, isolated memory
peaks and multi-worker proof remain open. No end-to-end compression
speed inference is possible from this transcoder.

## Reproduction

Use the same paths as [1499–1500](quarter.md) and numbered sources
in AST Bench/research1075/<ID>. Build with the matching lab<ID>.cmd.
Use the numbered snapshot for experiments prior to changes to the
drivers. Run rank<ID> with Baseline and duo1489.dll and keep
budget-reader.dll beside it. Only 1510 and 1512 run without arguments.
For 1509 append the paths in results/hold1509.csv in order and check
the hashes before and after. Selection used wide-hold.ps1 before any
later panels. Use the current checker with all prerequisite CSVs,
including 1500. Run `py -B cmd-check.py results/<ID>.csv`.

The frame driver links engine_zstd-build/lib/Release/zstd_static.lib,
SHA-256 D339DA31AE2F7769796FCCA913FC02E387B96321AC9331EA1128662D0EC15D6E.
The 1507 and 1508 /MD builds gave a static CRT link warning. 1509
and subsequent frame tests use /MT to match the library. The pinned
block API still emits its deprecation warning. 1511 independently
rechecks every 1508 size and the single-window reader under /MT.
