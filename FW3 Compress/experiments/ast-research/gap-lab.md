# Probing gaps in literal runs, starting at 1247

Local i7-12700H only. Unchanged 659 reference, 4 MiB independent
in-memory frames, checksum and decoder. No desktop, production or
Silesia run. These research adapters only accept trusted inputs.
The generators change scratch objects. No external source edits.

## 1247. What lies between probes?

[Audit](results/1247.csv) on all 584 frames. After a missed pair at P
and P+1, use the actual table after both writes. Look up every skipped
position starting at P+2 with eight readable bytes, up to but excluding
the next pair. No simulated insertion or substitution for a collision.
Check the six source bytes on a hit, extend both ways within the block
and history, and wait for the real next match or block end. The usable
span ends before the actual next match starts. Count as promising only
if six or more bytes remain and six bits per literal outweigh eight bits
plus the bit width of distance+3. Overlaps among different opportunities
are possible. This is a ranking proxy, never an estimate of archive
savings. Require identical encoded bytes to 659 and full restoration.

| Medium | Regular | Address-normalized |
|---|---:|---:|
|Probe pairs|39,414,418|54,920,417|
|Misses|27,637,063|35,229,011|
|Skipped positions examined|3,201,069|40,903,096|
|Six-byte hits|18,178|3,301,892|
|Next match starts at or before alternative|3,981|1,376,434|
|Next match overlaps alternative tail|3,334|1,213,524|
|Entire span before next match|10,863|711,934|
|Pass the proxy|12,487|759,879|

Band boundaries in literal bytes are 0, 1, 4, 8, 16, 32, 64 and 128.
The kind column classifies the six bytes at P+2 for pair counts
and at the examined position for skipped counts. Classes 0/1 are
plain low/high first byte, 2 adjacent equal bytes, 3 any FF, 4/5 one
zero later/first, 6 two zeros, 7 three or more. Higher classes take
priority. On normalized data classes 7 and 1 pass at 4.50% and 1.03%.
The normalized rate falls from 2.44% in band 0 to 0.45% in band 7.
Regular data skips only in band 7. Hard has 75,454,738 skipped positions
and just 83,721 passing offers. A single long copy can trigger many
overlapping offers. Do not tune for one such file or offset.

## 1248–1249. Can the existing word predict the next probe?

[1248](results/1248.csv) changes the normalized miss stride based
on the existing 64-bit probe word. Prior [1180](worker-cost.md)
tested unconditional changes and run length thresholds on seven-byte
keys. Here each candidate recognizes content on a six-byte key.
[1249](results/1249.csv) instead keeps the existing step and left
probe, then chooses between P+1 and P+2 for the right probe. On a
match, backfill the unselected position. Keep the repeat test at P+2.

Take every fifth medium frame starting at 0, then the 19 with tag 243.
Rotate archived 659, the equivalent in-build 654 matcher and twelve
variants on CPU 0. Discard one warmup and sum per-frame medians of
five trials. Each run checks 1,596 round trips with the archived
decoder. All reported times in ms. Both controls must produce identical
bytes and all variants must have stable sizes.

| Run | Mode | Bytes vs 659 | Encode | Decode | Size wins |
|---|---|---:|---:|---:|---:|
|1248|659|0|171.313|65.728|0|
|1248|654|0|173.470|65.667|0|
|1248|673, shorter step on any zero|−252,980|190.222|66.644|19|
|1248|674, step 2 or 4|+678,332|172.628|66.195|0|
|1249|659|0|169.397|65.492|0|
|1249|654|0|170.198|65.958|0|
|1249|687, right at P+2 if byte 7 is zero|−96,165|172.396|65.961|19|

Baseline 29,146,045 bytes. All 24 candidates cost encode time.
673's gain costs 11.04%. 687 retains a smaller gain at 1.77% cost.
Keep 687 for a fixed build. No timing conclusion based on this screen.

## 1250. SIMD markers on long literal runs

[1250](results/1250.csv) tests all 94 regular frames with skipped
positions in 1247. 20 easy, 52 medium and 22 hard. Each frame rotates
14 methods with one warmup and three trials on CPU 0, checking 5,264
restores. Times sum per-frame medians. IDs 694–701 find the first
marker at or after P+4 with an AVX2 mask or scalar equivalent. Only
the next probe is nominated, all original match checks are mandatory.
IDs 702–705 increase stride by one every 64, 32, 16 or 8 bytes.

| Mode | Hard bytes vs 659 | Hard encode change | Medium bytes vs 659 | Medium encode change |
|---|---:|---:|---:|---:|
|694, low 3 bits zero|−319,623|+47.36%|+17,568|+2.27%|
|697, low 6 bits zero|−230,306|−1.37%|+99,971|+1.69%|
|699, start at 256 literals|−289,939|+14.04%|+3,112|+2.87%|
|705, scalar /8|+2,491,425|−28.57%|+7,553,169|−13.30%|

697 wins on size in 21/22 hard frames, but only 12/22 for time.
Its full screen is 116,488 B smaller and 0.61% slower. In 699 the
medium size penalty largely disappears with a longer threshold.
Next isolate blocks with few matches, measure the effect of scanning
two SIMD words in parallel and keep the normal path on dense blocks.

## 1251. Sparse-block prediction

[1251](results/1251.csv) repeats 1250's 5,264 checks. Each frame
starts with the standard matcher. If the previous block emitted
fewer than one sequence per 128 bytes on average, a long literal
run in the next block can jump to a marker. The state belongs to
the worker and resets on every new frame. No wire fields. Scan two
32-byte words in parallel and use the lowest matching bit or 64
when the mask is empty. Check both loads against the block end.

706–709 vary the low-bit mask from 5 through 8 bits. 710 and 711
begin at +16 and +8 instead of +4. 712–715 begin after 128, 512,
1024 or 64 literals instead of 256. 716 and 717 vary the previous
block's density threshold. See [gap-lab.hpp](gap-lab.hpp) and
[slot.hpp](slot.hpp). The scalar fallback was not timed.

| Mode | Hard bytes vs 659 | Hard encode time | Hard wins | Medium bytes vs 659 |
|---|---:|---:|---:|---:|
|659|0|62.400| |0|
|654|0|65.314|6/22|0|
|709|−205,041|59.139|15/22|+2,514|
|712|−181,267|56.241|17/22|+5,038|
|714|−271,536|73.027|0/22|+351|
|715|−132,524|51.808|19/22|+13,244|

Advance 715 on speed. The whole 94-frame screen saved 112,530 B
and 1.37% encode time, while decode took 0.70% longer. This includes
the cost on the 52 ordinary medium frames. The 22 hard frames only
cover part of one set and are deliberately enriched for long runs.
Check the full sets before discussing end-to-end impact.

## Reproduction

Use [1235's build flags](decode-cost.md), replacing -WalkFixed 654
with 669 for 1247, 0 for selectable studies 1248–1251, and the
candidate ID for fixed runs. Each snapshot under AST Bench/research1075/ID
has the exact sources, DLLs, egID.cmd build command and labID.cmd driver
command for the local x64 toolchain. Run from the scratch directory
with the original codec headers and 948 optimized objects. Use
Baseline as the first driver argument. Redirect stdout to results/ID.csv.
Validate with py -B gap-check.py results/ID.csv. Keep 1244 and 1247
as references. For gap-long, the text manifest is one set and frame
index per line, first occurrence in 1247 with route 0 and tested > 0.

| ID | Driver | Arguments following Baseline |
|---|---|---|
|1247|gap-audit|next659.dll encode1247.dll|
|1248|gap-screen|next659.dll encode1248.dll 670 12|
|1249|gap-screen|next659.dll encode1249.dll 682 12|
|1250|gap-long|next659.dll encode1250.dll gap1250.txt|
|1251|gap-long|next659.dll encode1251.dll gap1251.txt 706|
|1252|prefix-full compiled with GAP_CANDIDATE=715|next659.dll encode1252.dll|
|1253|decode-edge|next573.dll next659.dll encode1252.dll 715|
|1254|prefix-full as 1252|next659.dll encode1252.dll --batch followed by JARs|
|1255|prefix-full compiled with GAP_CANDIDATE=687|next659.dll encode1255.dll|
|1256|decode-edge|next573.dll next659.dll encode1255.dll 687|
|1257|prefix-full as 1255|next659.dll encode1255.dll --batch followed by DLLs|
|1258|gap-marker|lab1258.cmd builds scalar and AVX2 executables, no arguments|

## Fixed sparse policy 715

[1252](results/1252.csv) alternates the two fixed DLLs in the same
worker pool. Discard a warmup, report median wall times, check each
restore, require stable packed bytes per variant, cross-read both
streams and reject modified checksums. Peak process working set
3023.41 MiB including the two codecs and harness. 10,804 timed
and warmup round trips. Totals include the medium set once.

| 610 MB | Bytes change | Encode ms 659 / 715 | Decode ms 659 / 715 | Encode wins |
|---|---:|---:|---:|---:|
|Easy 20|+7,861|66.168 / 66.384|37.691 / 38.363|3/6|
|Medium 1|+13,244|1453.928 / 1459.383|532.879 / 526.639|2/4|
|Medium 20|+13,244|179.167 / 180.065|64.277 / 65.323|6/10|
|Hard 20|−132,524|46.363 / 46.425|43.780 / 44.286|2/6|
|Random 20|0|29.862 / 30.053|29.623 / 29.420|3/6|

Total 1,493,113,887 to 1,493,002,468 bytes. The screen excluded
frames with no skipped positions in the baseline. Starting at 64
can change these too, which explains the extra easy size penalty.
The 22 hard frames in the screen supplied the last finishing frame
in every paired run of the hard set. Their sum of worker durations
rose 1.05% and summed thread cycles rose 5.06% at 20 workers.
The one-worker screening win did not generalize to parallel work.
These are separate measurements without hardware cache counters.

[1254](results/1254.csv) uses the [139-file JAR batch](results/hold1254.csv).
Take nonempty installed Android SDK JARs in full path order,
exclude hashes from previous hold*.csv files and duplicates,
and concatenate the listed relative paths under LOCALAPPDATA/Android/Sdk
in RAM. No extraction. 231,659,510 bytes to 202,807,536 / 202,662,426.
No normalized frames. 3,808 round trips, peak 1152.21 MiB.

| Workers | Encode ms 659 / 715 | Encode wins | Decode ms 659 / 715 | Decode wins |
|---|---:|---:|---:|---:|
|20 automatic|39.575 / 39.219|5/10|17.476 / 17.899|5/10|
|14 physical|38.791 / 37.265|5/8|17.144 / 17.355|2/8|
|20 pinned|40.858 / 38.465|8/8|17.790 / 17.698|4/8|
|CPU 0|170.086 / 148.567|4/4|45.653 / 47.275|1/4|

The JAR batch is spent. Single-worker encode took 12.65% less time
and decode took 3.55% more. Thread pinning changes the result.
Keep 715 for sparse data research only.

## Fixed right-probe policy 687

[1255](results/1255.csv) repeats the 659 comparison with 687. Only
medium is timed. The remaining sets get one checked warmup pair.
5,548 round trips and 3006.94 MiB process peak. The four sets together
went from 1,493,113,887 to 1,492,651,410 bytes. Medium accounts for
all 462,477 B saved, 236,699,122 to 236,236,645 B. Of 94 normalized
frames 92 shrank and 2 grew. Regular frames stayed byte-identical.

[1257](results/1257.csv) uses [139 separate DLLs](results/hold1257.csv).
Read group 0 under Program Files/dotnet/shared/Microsoft.WindowsDesktop.App/8.0.34
and group 1 under Windows/System32. Sort by name in each group,
exclude hashes from earlier hold manifests and duplicates. Group 1
takes the first 80 in the size range [1,100,000, 1,900,000).
Verify listed digests before concatenating in memory. 191,730,504
bytes in 46 frames to 72,509,195 / 72,328,623 B. All 31 normalized
frames shrank. 3,128 round trips and 940.78 MiB process peak.

| Input and workers | Encode ms 659 / 687 | Encode wins | Decode ms 659 / 687 | Decode wins |
|---|---:|---:|---:|---:|
|Medium CPU 0|1433.111 / 1486.940|0/4|527.342 / 550.381|1/4|
|Medium 20 automatic|181.899 / 182.199|4/10|65.062 / 63.396|9/10|
|DLLs CPU 0|448.585 / 453.805|1/4|171.874 / 167.083|3/4|
|DLLs 14 physical|64.751 / 66.743|1/8|21.238 / 21.784|2/8|
|DLLs 20 automatic|57.843 / 58.045|3/10|20.898 / 21.063|3/10|
|DLLs 20 pinned|58.319 / 59.667|2/8|22.257 / 22.145|4/8|

Keep the size result. No general speed win. This DLL holdout is spent.
The two candidates were tested separately. Do not add their savings.

## Correctness and next steps

[1253](results/1253.csv) and [1256](results/1256.csv) each cover 322
guarded inputs with 659 and the candidate, 644 streams per run.
Use 46 sizes near boundaries from 4096 to 4194304 B, actual normalized
data, offset and run patterns, text and two new sparse-copy generators.
Require deterministic candidate bytes, decode with 573, 659 and the
candidate, and reject changed checksum, short output and truncated input
with the candidate reader. Packed lengths changed for 17 pattern-3
inputs with 715 and 35 pattern-0 inputs with 687. Changes to the new
synthetic patterns alone were insufficient to demonstrate coverage.
[1258](results/1258.csv) independently tests marker selection against a
byte-by-byte reference at a guard page and lane choice against byte 7.
465,450 marker cases and 43,977 lane cases per build, scalar and AVX2.
All passed. No general safety claim for arbitrary malformed archives.

| Candidate | DLL bytes | SHA-256 |
|---|---:|---|
|715|1,808,896|66c969f7e42c4398a49ac8d05a1f586bbb4ef19125e29e72419de42ac9d9516b|
|687|1,808,384|d4a541496c79183630c9c9d8d62a8e2f7245ae2283c4b345e82a09f8bff69c42|

Keep 659 for balanced work. Neither candidate passed the joint speed
and size requirement. Next distinguish the effect of position choice
on **future insertions** from its immediate benefit to lookup. In 687
P+7 is the last byte of the candidate key at P+2. Measure both stream
effects independently with identical table capacity and six-byte
verification. Earlier one-entry tests 1151 did not isolate this
conditional shift of the second insertion. For 715, investigate why
the pinned and serial savings disappear in automatic placement before
changing the scheduler. Keep the Silesia baseline frozen.
