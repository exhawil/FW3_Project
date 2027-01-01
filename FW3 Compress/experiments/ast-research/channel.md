# How much of the stream uses FW3 code?

Experiments 1876–1889, i7-12700H, Windows x64. Silesia remains
unseen in this series. No desktop runs, competitor reruns, production
format or installer changes. Retain 1860 as the speed control.

## Coverage of 1860

Count each byte once immediately before inverse transforms. FW3 covers
matches from its own command stream, coded literals and sparse copies.
Direct includes raw blocks, stored literals and sparse gaps. Other
includes standard-coded matches, literals and RLE. The denominators
below are all input and all input minus direct. Data from [1864](results/1864.csv)
reconciled per frame with [1863](results/1863.csv) by [channel-proof.py](channel-proof.py).

|Class|FW3|Direct|Other|FW3 / input|FW3 / coded|
|---|---:|---:|---:|---:|---:|
|Easy|606,679,536|73,348|3,247,116|99.46%|99.47%|
|Medium|602,748,706|6,876,948|374,346|98.81%|99.94%|
|Hard|13,864,852|590,920,581|5,214,567|2.27%|72.67%|
|Random|0|610,000,000|0|0%|undefined|
|All|1,223,293,094|1,207,870,877|8,836,029|50.13%|99.28%|

The 1,485,577,655 output bytes comprise 274,550,660 FW3, 3,104,557
standard, 1,207,870,877 direct and 51,561 framing bytes. FW3 supplies
18.48% of total output and 98.88% of coded output excluding direct
and framing. Output share is especially sensitive to raw data.

FW3 implements Slot search, distance rank and length models, two-lane
tANS commands, Wide Huffman literals with sampled phrases, and sparse
copies. LZ, ANS and Huffman are established methods. Zstd still provides
the context, window, block infrastructure, primitives and standard
fallbacks. These are data shares, not measures of originality, source
lines or runtime. The earlier [production 1064](emit.md) search and
reference metric measures a different stage. Do not extrapolate to an
installed binary or another input mix.

## Split only when the match lengths justify it

The [previous screen](joint.md) identified a dependence between match
length and literal gap. Keep each distance context and the existing rank
and length alphabets. 1876 uses one length model per gap group (0, 1,
2, 3+). This hurts 135 easy frames and saves bytes in all 146 medium
frames. 1878 reconstructs each control command section byte for byte
and records [scores](results/1878.csv). [channel-cost.py](channel-cost.py)
joins them with the real mode 2 section costs in [1867](results/1867.csv).

[channel.hpp](channel.hpp) estimates information gain from splitting
the three positive-gap histograms. Approximate `16 * x * log2(x)` with a quadratic on each
power-of-two interval. Evaluate the first 16 length bins and collapse
the remainder into one bin. Split for estimated savings of at least
224 bits. The score approximates the benefit before extra table costs.
The empirical threshold charges for those costs.

|Decision rule|Net bytes saved over 1860|
|---|---:|
|Always split|259,980|
|Command count at least 3,072|293,664|
|4 bins, 96 bits|342,929|
|8 bins, 128 bits|357,353|
|16 bins, 224 bits|370,521|
|42 bins, 256 bits|371,507|
|Free choice of the better of two actual sections|372,956|

The selected 4,935 splits in 11,467 sections capture 99.35% of this
limited hindsight opportunity. The 42-bin alternative adds only 986
bytes of savings. Both even and odd development frames informed model
selection. Neither partition is a validation set.

1876 uses private tags 248/249. 1879, 1881 and 1883 use 250/251.
With a minimum match of three, at most 43,690 commands fit in 128 KiB.
For a pooled positive-gap model, add 43,690 to the nonempty section
count. Force four models above 21,845 commands. Empty sections keep
their original two-byte representation. No extra flag bytes.

1881 normalizes eight frequency counters per AVX2 division and masks
the tail. The numerator stays below 2^24. Below 256 the float spacing
is at most 1/65536, smaller than the minimum nonzero distance to the
next integer, 1/43690. Quotients from 256 through 256.5 truncate to
256. [1885](results/1885.csv) compares all 954,473,585 legal pairs to
integer division and tests 174,760 guarded histograms. 1883 also puts
both model indices in the gap table. It avoids two 2 KiB table copies
at the cost of extra index operations per command.

## Results

Four 610,000,000-byte RAM classes, 146 externally delimited frames per
class, maximum 4 MiB. Sizes include all emitted fields, dictionaries,
maps and checksums. No archive index or disk I/O.

|Class|1860 bytes|1876 delta|1879 / 1881 / 1883 delta|
|---|---:|---:|---:|
|Easy|50,932,333|+67,072|−22,387|
|Medium|229,791,438|−327,052|−348,134|
|Hard|594,851,986|0|0|
|Random|610,001,898|0|0|
|Total|1,485,577,655|−259,980|−370,521|

All four trials match predicted size deltas on every frame. Each run
verifies all restored bytes, 1,448 malformed inputs and 584 cross-format
rejections. [1886](results/1886.csv) compares the three adaptive
implementations on 714 guarded buffers including 71 capacity refusals.
[1889](results/1889.csv) checks 1,831 synthetic sections, 970,962
triples, all 33 gap symbols, both count thresholds and 7,321 rejections.

Median paired elapsed-time change vs 1860 in percent. Each cell gives
encode / restore. One warmup, four alternating pairs on one P-core, six
on 20 workers. Each comparison verifies 7,008 restores. Timings vary
across runs. Use paired deltas within a run.

|Trial|Easy 1|Medium 1|Easy 20|Medium 20|
|---|---:|---:|---:|---:|
|[1876](results/1877.csv)|−0.44 / +0.68|+2.27 / +2.74|+0.00 / −0.51|+1.04 / +2.37|
|[1879](results/1880.csv)|+1.27 / +6.25|+0.20 / +2.90|+0.18 / −1.22|+0.26 / +2.10|
|[1881](results/1882.csv)|−1.61 / +3.16|−3.96 / +0.20|−2.34 / −0.16|−0.08 / +2.55|
|[1883](results/1884.csv)|−0.63 / +2.12|−2.48 / +4.65|+0.76 / −0.15|−1.89 / +1.84|

[1887](results/1887.csv) peak process working sets on medium including
the input and harness, 1860 to 1881, rise from 604.398 to 604.418 MiB
on one worker and 881.352 to 881.832 MiB on twenty. One run per cell.

[1888](results/1888.csv) tests 1881 on [149 new files](results/hold1888.csv)
with no SHA-256 overlap with earlier hold manifests. Same installed
software families may still be related. 32 each of DLL, header, HTML,
library and 21 XML files, 54,078,661 bytes. The independent scalar
1879 path supplies expected packets. Check all bytes on each restore.
Sum per-file single-core medians of six trials after warmup.

|Path|Bytes|Encode ms|Restore ms|
|---|---:|---:|---:|
|1860|17,206,341|108.003|39.453|
|1881|17,169,508|108.874|40.685|

67 files shrink, 82 tie. DLLs save 27,083 bytes, libraries 9,621,
headers 129. The size gain transfers but encode takes 0.81% longer
and restore takes 3.12% longer. Keep 1881 for research only. Dropping
the table copies in 1883 fails to establish a consistent decode gain.
Next isolate setup cost by applying vector normalization to the unchanged
1860 format alone. Reserve new validation inputs for that comparison.

## Replay

Use the numeric snapshot directories under Documents/FW3 Data/FW3
Compress/AST Bench/research1075 and the same Baseline folder as in
[joint.md](joint.md). Save driver stdout as results/<ID>.csv.

* For 1876, 1879, 1881, 1883 run rank<ID>.exe with Baseline, duo1860.dll
  and duo<ID>.dll. Run the next batch executable with the same arguments.
  Convert its raw output with joint-batch.py results/<batch>.csv <batch>.raw.
* 1878 uses rank1878.exe with Baseline and duo1860.dll. Run rank1885.exe
  and rank1889.exe without arguments. 1886 uses rank1837.exe with DLLs
  1879, 1881 and 1883 in that order.
* For 1887 use mem1838.exe with Baseline, DLL, numeric ID and workers.
  Append 1860, 1879, 1881, 1883 for one then twenty workers to the 1838
  header. For 1888 use rank1888.exe with DLLs 1860, 1881 and 1879 and
  the saved manifest paths in order. Verify input hashes before and after.
* Run channel-check.ps1 to check DLL and result hashes, recompute
  decisions, verify the input and output shares and audit all batches.
