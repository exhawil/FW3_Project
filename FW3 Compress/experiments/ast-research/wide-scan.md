# Literal scanning, code lengths and eligibility

Experiments 1464–1476 follow [the 320-symbol study](wide.md).
The reference is still 659. All numbers here are local i7-12700H
memory measurements on the four development classes or separate
file panels. No production changes, competitor retiming, desktop
use or new Silesia run. All private frames include restoration
information. Raw frame boundaries and the 4 MiB partition are
external as before. This tests the codec, not the installed archive UI.

## 1464–1466. Removing the pair dependency

The old writer learned 64 pairs for each frame. A hit advanced
the next dictionary lookup by two bytes. A miss advanced by one.
[wide-scan.hpp](wide-scan.hpp) tries two ways to remove this dependency.

* Issue all eight overlapping lookups. Combine their hit bits and
  one incoming skip bit to index a 512-entry table. Each entry
  simulates the original greedy rule and holds a byte shuffle, count
  of committed symbols and carry into the next group. The 16-bit
  candidates are either the input byte or 255 plus a dictionary ID
  from 1 through 64. Store eight words, advance by only the number
  committed and count the dense array separately. At least nine
  source bytes remain before each vector operation and the number
  of committed words cannot exceed the number of bytes already read.
* Alternatively cut the input into independent ranges where no
  eligible pair crosses the boundary. Process those ranges concurrently
  on one core. Finish the uneven tails serially and compact the ranges.
  Extra scratch and tail work limit this approach.

1464 uses the same 6,276 sections as 1459 in the Clang screen,
184,610,496 literal bytes. Every output must match the scalar
reference exactly. 150,624 comparisons. Times in ms per pass,
excluding one warmup. These include symbol coding and output.

|Writer|Pass 1|Pass 2|Time change vs 11|
|---|---:|---:|---:|
|11, previous|345.116|331.952|0%|
|19, eight scalar lookups and SIMD commit|205.119|204.252|−39.54%|
|35, AVX2 gather and SIMD commit|238.085|234.659|−30.18%|
|51, two independent ranges|462.685|464.708|+36.97%|
|67, three ranges|356.184|354.890|+5.02%|
|83, four ranges|311.985|311.743|−7.88%|
|99, four ranges and separate counts|320.736|318.518|−5.59%|
|115, six ranges|301.442|301.782|−10.91%|

1465 repeats the 3,640 guarded inputs with writer 19, checks exact
wire bytes, 18,200 restores, 16,816 required failures and short
writes. In 1466 all 146 frames match 1460 byte for byte. The table
shows medians for the full 610 MB medium set. Compare each candidate
against its control in the same run. Percent changes elsewhere are
medians of paired ratios. The two statistics need not be equal.

|1466, ms|659|1460|1466|
|---|---:|---:|---:|
|1 encode|1421.917|1870.039|1539.893|
|1 decode|500.463|515.252|517.978|
|20 encode|160.953|215.777|190.930|
|20 decode|60.576|62.796|62.998|

All three single and six parallel pairs improve encoding over 1460
(−17.65% and −12.38%). No clear decoder change. Keep writer 19.
The x86 research build already targets Alder Lake. There is no new
CPU requirement in the release.

## 1467. Decoder study

Encode with 1466. Use identical frames across all eight readers.
Each lookup produces a length, value and byte count. Try prefix sums
of packed words in place of serial stores. Format 1 reserves bits
18–21 for output counts. Format 2 reserves the top nibble and puts
the bit length at the bottom. Formats 3 and 4 combine adjacent
outputs before storing. Use four or five rounds per refill.

|Reader|Format / rounds|1 worker ms|20 workers ms|
|---|---|---:|---:|
|0|original / 4|517.792|63.222|
|1|1 / 4|526.595|62.247|
|2|2 / 4|516.003|62.767|
|3|3 / 4|525.034|62.570|
|4|4 / 4|524.967|62.978|
|5|1 / 5|523.090|62.179|
|6|2 / 5|511.230|63.246|
|7|3 / 5|524.590|62.630|

14,016 verified restores and 1,168 checksum rejection checks.
Reader 6 wins four single pairs but only three of six parallel
pairs. Reader 1 wins all parallel pairs but loses three of four
single pairs. Keep the original for the next experiment.

## 1468–1471. Remove the fixed-length penalty

1468 accounts for all stored bytes and independently checks the
Kraft sum for every coded section. Easy has 845,745 absent symbols
in 4,166 tables. Each table costs 160 bytes, even when there are
few literals. The old 216 method grows easy by 242,889 bytes.

[wide-tables.hpp](wide-tables.hpp) assigns two canonical codes to
the 12 possible lengths. One gives a one-bit code to zero, the other
uses two or three bits for common lengths. Estimate both costs exactly
and fall back to nibbles if neither is smaller. Use two spare bits in
the symbol count for selection, with one reserved invalid state.
Decode two lengths per 12-bit table lookup. Jump lengths always
follow, so a bounded final 64-bit read requires no extra padding.
Check the encoded padding bits. A separate private tag 217 prevents
confusion with the 216 decoder.

1469 guarded tests verify 18,200 restores and 20,404 expected errors.
1470 rotates 659, 1466 and the new 1470 on medium. 4,818 frame restores
in each of 1466 and 1470. 1471 verifies 584 frames against 659 and
re-encodes every stored length table. Both inventories include
1,168 restores each. New tables can also make previously raw literals
worth coding. The number of stored tables therefore changes.

|Set|659 bytes|1466 bytes|1470 bytes|Sparse / dense|Table bytes in 1470|
|---|---:|---:|---:|---:|---:|
|Easy|51,560,881|51,803,770|51,476,423|4468 / 29|376,264|
|Medium|236,699,122|233,015,853|232,726,020|404 / 5653|677,087|
|Hard|594,851,986|594,853,666|594,851,600|0 / 45|5,069|
|Random|610,001,898|610,001,898|610,001,898|0 / 0|0|

In 1470 the 1470 vs 1466 time changes are −2.57% / +3.90% for
single encode / decode and +8.17% / +2.47% for parallel. All 146
medium frames shrink vs 1466. Extra length decoding costs time
and the size improvement alone does not justify promotion.

## 1472–1475. Charge only for frames likely to benefit

1472 delays dictionary training until the first actual wide literal
request and skips ranking displaced single-byte symbols. A non-flat
frame without any literal requests still generates the same trailer.
All 584 frames must match 1470 exactly. Each of 1472 and 1475 uses
three engines in rotation, a warmup, three CPU 0 trials and six
20-worker trials per class. Every timed operation covers a full
resident 610,000,000-byte class. Verify outside timing. Each experiment
checks 19,272 restores including warmup. Peak working sets of 3,684.04
and 3,685.03 MiB include all three contexts, data and test buffers.

In 1472 random single encode drops from 144.830 to 71.898 ms and
parallel from 31.656 to 28.655 ms. All 146 random frames are flat.
Hard has 124 flat frames and 22 conventional frames. Hard single
encode drops from 356.202 to 282.881 ms, still far above 659 at
152.178 ms for just 386 bytes saved. On the independent 1473 panel
of 24 files (17,948,100 bytes) all 504 restores pass. 1470 and
1472 match exactly. Both shrink all 12 DLLs 3,504,603 → 3,437,315
and grow all 12 headers 548,373 → 550,689 bytes vs 659.

1474 exercises all 65,536 possible 16-edge hit masks with both
incoming carry values against greedy scalar parsing. The two
lookup tables cover all 8,192 entries. Of 12,000 generated length
vectors 5,002 retain raw nibbles, 2,167 choose sparse, 4,831 dense.
224,450 short spans at a guard page, 5,260 nonzero padding cases and
all reserved selectors tested on coded vectors are rejected.

[wide-policy.hpp](wide-policy.hpp) uses 16 equally spaced windows
of 128 bytes each. For a uniform independent source the expected
sum of squared deviations of 16 high-nibble counts from eight is
16 × 128 × (1/16) × (15/16) = 120. Require more than twice this
evidence in over half the windows. A localized header alone cannot
trigger wide coding. This is a heuristic, not an entropy estimate.
The decision uses no file name, path, extension or corpus label.
1475 verifies the actual bytes against the selected reference and
records the votes for every non-flat frame. All easy and medium
frames use 217. Hard and random emit 659 bytes exactly.

|1475 set and workers|659 ms E / D|1472 ms E / D|1475 ms E / D|
|---|---:|---:|---:|
|Easy 1|557.351 / 217.369|593.249 / 221.092|594.364 / 227.037|
|Easy 20|59.661 / 35.234|65.909 / 35.294|66.307 / 35.779|
|Medium 1|1319.227 / 494.774|1496.161 / 517.251|1488.101 / 517.567|
|Medium 20|161.727 / 59.462|196.456 / 64.038|191.419 / 63.442|
|Hard 1|152.463 / 71.611|300.219 / 70.239|156.340 / 71.022|
|Hard 20|44.653 / 41.055|63.869 / 41.701|44.220 / 41.495|
|Random 1|73.147 / 41.222|72.776 / 40.626|74.337 / 41.402|
|Random 20|28.547 / 28.404|28.476 / 28.794|28.407 / 28.559|

All hard pairs improve over 1472 (−45.34% / −30.62% encode time
for one / 20 workers). The policy gives up 386 bytes on hard.
Easy and medium retain 84,458 and 3,973,102 bytes of savings vs 659.
Medium still costs 12.80% / 17.20% longer to encode and 4.35% /
6.81% longer to decode vs 659 on paired times. Do not compare
separate runs as if they were paired trials.

## 1476. Separate real files

Freeze the policy before sampling. Extend the existing manifest
selection to additional system and toolchain file types. Exclude
previous hold hashes and verify all inputs. 72 files, 59,496,229
bytes. Rotate three methods on CPU 0 after one warmup, six trials
per file. Check 1,512 restores and exact selected output bytes.
Times sum per-file medians in ms. All three include their headers.

|Type, 12 each|659 bytes|1472 bytes|1475 bytes|1475 smaller / larger vs 659|
|---|---:|---:|---:|---:|
|DLL|2,745,846|2,690,780|2,690,780|12 / 0|
|EXE|6,844,400|6,797,252|6,797,252|11 / 1|
|Header|487,138|489,394|489,394|0 / 12|
|JPEG|10,152,329|10,131,274|10,152,329|0 / 0|
|LIB|1,454,962|1,452,181|1,452,181|11 / 1|
|TTF|4,482,490|4,383,085|4,383,085|12 / 0|
|Total|26,167,165|25,943,966|25,965,021|46 / 14|

659 takes 82.758 / 30.049 ms. 1472 takes 119.508 / 32.612 ms.
1475 takes 108.190 / 31.643 ms. On JPEG it gives up 21,055 bytes
to reduce encoding from 20.848 to 9.133 ms. Dense source bytes do
not guarantee that post-parse literals can benefit. All 12 headers
still grow. Keep the experiment private. Next test a predictor based
on literal yield and pair savings after the first completed block,
using development data only. A frame decision must precede output
or the format must explicitly signal independent block choices.

## Reproduction

Use the scratch layout and pinned inputs in [wide.md](wide.md).
Build from the corresponding archived snapshot via br<ID>.cmd
and lab<ID>.cmd. Preserve the original paths or adjust them to
the extracted sources and toolchain. All CSVs used by the verifier
must stay together in results.

* 1464 uses duo-inventory.cpp with Baseline and duo1447.dll.
  1465, 1469 and 1474 are standalone tests with no arguments.
* 1466 and 1470 use wide-full.cpp with Baseline, next659.dll,
  duo<control>.dll, duo<ID>.dll, 4, 4, ID. Controls are 1460
  and 1466. 1467 uses duo-read.cpp with Baseline, duo1466.dll,
  duo1467.dll. 1468 and 1471 use wide-budget.cpp with Baseline,
  next659.dll and duo1466.dll or duo1470.dll.
* 1472 and 1475 use the wide-full.cpp arguments above with controls
  1470 and 1472. Save original stdout as ID.raw. Prefix each data
  row with the 1-based group number and keep one header prefixed
  by set. Split vote records to votes1475.csv in encounter order.
  Pass the original raw path as an extra argument to the verifier
  to check that both normalized streams reproduce stdout.
* 1473 and 1476 use wide-real.cpp, next659.dll and two duo DLLs
  (1470/1472 or 1472/1475), then the manifest paths in order.
  Run `py -B interleave-check.py results/<ID>.csv` on each output.
