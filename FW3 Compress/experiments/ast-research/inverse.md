# Address restoration from experiment 1166

Use the same Core Ultra 7 265K desktop, original 610 MB medium set,
4 MiB external frames and pinned -Segments build as verification.md.
No competitor or Silesia timing here. Keep production 1064 unchanged.
The sources and executables are archived in AST Bench/research1075/<ID>.

## 1166 | Where the time goes

Run frontier.exe <Baseline> --inverse-profile with affinity 1, then
py -B inverse-profile.py results/1166.csv. All 146 frames, 420 and
488, one warmup and three measurements of each. Compare every byte
and verify XXH3 in both the split path and the regular decoder.
Sum per-frame medians. Timers in the CSV are microseconds, table in ms.

| Mode | Inner decode | Address pass | Checksum | Whole decoder |
|---|---:|---:|---:|---:|
| 420 | 333.935 | 0.003 | 12.134 | 342.148 |
| 488 | 311.043 | 71.599 | 10.841 | 390.874 |

The split path deliberately uses one-shot decode and a separate full
hash. The whole path interleaves checksumming and uses the actual 420
or 488 implementation. Its time cannot be computed by adding the parts.
The decrease in core work offsets only part of the new pass. On this
data the pass would have to approach 23 ms at unchanged core cost.

Of 610,000,000 bytes, 381,115,520 were active in 23,262 tiles. Among
5,954,930 fixed 64-byte groups in transformed data, 18.99% had no
candidate, 23.87% had one and 57.14% had multiple. Of 11,758,624
selected operands, 29.97% used a two-byte opcode, 8.87% were ineligible
and 6.67% crossed a group boundary. Another 400,036 apparent starts
were hidden by a preceding operand. Survey outside timing.


## 1167–1169 | Isolate scanning

Run frontier.exe <Baseline> FLAG with affinity 1 and redirect stdout
to results/ID.csv. Use py -B operand-test.py results/ID.csv. Same 16
medium samples as 1159. Of 64 MiB, 34,704 KiB are active. Force the
466 tile map in these diagnostics, even on low-coverage frames.
Time the transform only, excluding selection, scratch copy, checksum
and compression. Seven rotations. Report sum of frame medians. Check
every transformed byte against the baseline and every restored byte
against the input, including inactive areas. The no-argument self-test
compares each scanner with a scalar reference on 1,025 adversarial
inputs including all lengths 0–511, shifted frame coordinates, long
tiles and opcode-heavy data. The AVX2 profile uses BMI1 instructions.

* 1167 --operand. 491 and 492 use shifts to discard four or five
  subsequent starts, gradually advancing past boundary crossings.
  Even variants 492 and 494 use a low-nibble lookup. 493 and 494
  carry a prefix skip between fixed 64-byte groups. 495–500 process
  one, two or three entries unconditionally with unchanged stores
  on exhaustion. 501–504 limit each window to two to five operations,
  revisiting any unconsumed suffix. The fixed work costs too much.
  494 reduced inverse time from 6.468 to 6.403 ms, only 11/16 wins.
* 1168 --ends. A ModRM byte satisfying (m & 199)==5 cannot equal
  E8/E9. Shift two-byte opcode starts left by one position and merge
  with one-byte starts. With 63 starts per group the last opcode byte
  now fits in a 64-bit word. After consuming the lowest end bit, drop
  the next four positions and any pair ending at the fifth. Carry
  the exact forbidden start prefix to the next group. 505/506 use
  the new representation. 507/508 also detect the following group
  before patching the current one. 509–512 try parallel conflict
  elimination with an ordered fallback on chains. 513–516 defer
  address writes through a temporary list. Even IDs use the shuffle.
  507 cuts forward 7.455 → 4.918 ms and inverse 6.578 → 4.621 ms
  with 16/16 wins in each. 505 alone reached only 6.404 ms inverse.
  Adding lookahead accounts for the
  largest observed difference in this screen. The two effects need
  a matched staged version of the original coordinate system to
  establish whether both are necessary.


* 1169 --batches. 517–526 stage groups of 2,3,4,6,8,16,32,64,128
  and 256 masks with 63 candidate starts each. 527–532 stage 2,4,8,
  16,32 or 64 full 64-byte masks and handle a pair in the last lane
  explicitly. All are faster than 488 in each direction on every
  frame but none beats 507's aggregate 4.958 / 4.682 ms. The tight
  pipeline needs only the following group's live masks.


* 1170 --pipeline. Compare 507 with staged versions of the original
  start mask (533,534) and with full 64-bit end masks. For the latter
  handle a single-byte opcode at offset zero first, then inspect
  one-byte starts at i+1..64 and pair starts at i..63. A common
  carry excludes the consumed prefix. 535/536 are one group ahead,
  537/538 two ahead. 539/540 try conflict elimination, 541–544 vary
  the shift used for dropping conflicts at one and two groups ahead.
  Even IDs use shuffle. Rotate by five for 14 methods.
  534 gave 4.830 / 4.498 ms against 7.402 / 6.561 for 488. 507 got
  4.952 / 4.579. 533 without shuffle gave 4.906 / 4.500. Staging
  the next group is sufficient. The small shuffle effect is uncertain.
  6,720 measured forward/inverse pairs across 1167–1170.

## 1171 | End-to-end comparison

Use --scan-full W and --peak W M following the procedure for 1162 in
verification.md. Use M=420,488,507,534 in order, W=1,20 with affinity
1 and FFFFF. Run py -B full.py results/1171. Every 507/534 frame must
also match the archived-in-memory 488 bytes from the warmup. All 168
whole data set runs including warmups and peak trials verified.
Only 144 of the 146 medium frames received the filter. The remaining
three groups had zero filtered frames. Medians of four rotations.

| Medium bytes | Mode | 1 encode ms | 1 decode ms | 20 encode ms | 20 decode ms |
|---:|---|---:|---:|---:|---:|
| 245,639,380 | 420 | 1028.843 | 357.738 | 76.018 | 27.801 |
| 236,903,369 | 488 | 971.230 | 408.594 | 75.197 | 33.462 |
| 236,903,369 | 507 | 953.520 | 386.145 | 75.518 | 33.328 |
| 236,903,369 | 534 | 951.430 | 385.962 | 73.257 | 33.343 |

534 reduced single-worker decode time by 5.54% vs 488. At 20 it
changed only 0.36%. The gap to 420 remains 7.89% and 19.94%.
534 beat 420 on all four encode rotations for both worker counts.
The four 610 MB groups sum to 1,493,318,134 bytes for 488/507/534.
For 534 their medians sum to 1523.114 / 621.479 ms on one worker and
143.608 / 93.608 on 20. Peak process working set on medium including
buffers was 1832.613 and 1938.539 MiB. 420 used 1832.590 and 1939.184.


## 1172 | Guard pages and external data

Build with -Segments on the local i7-12700H. Run --scan-guard. Place
507 and 534 on both sides of protected pages, checking the unused
space for writes. 22,920 cases with short, long, random, adjacent,
overlapping and boundary-crossing inputs. Every forward transform
matched the scalar implementation and every inverse recovered the
original. See results/1172-guard.txt.

Use --scan-check with the four full paths below, affinity 1, then
py -B target-check.py results/1172.csv. Same methodology as 1163.
144 file round trips, each byte compared. Distinct inputs for this
check. After this result these are development inputs. Shared byte
sequences with other data sets are possible.

    %LOCALAPPDATA%\Android\Sdk\ndk\28.2.13676358\toolchains\llvm\prebuilt\windows-x86_64\bin\clang.exe
    C:\Program Files\Microsoft Office\root\Office16\EXCEL.EXE
    C:\Program Files\Google\Chrome\Application\159.0.8154.113\dxcompiler.dll
    C:\Program Files\Google\Chrome\Application\159.0.8154.113\resources.pak

| File | 534 minus 420 bytes | 420 decode ms | 488 decode ms | 534 decode ms |
|---|---:|---:|---:|---:|
| Clang | +1,171,981 | 92.774 | 104.441 | 102.408 |
| Excel | +643,921 | 65.832 | 74.469 | 72.869 |
| DXCompiler | −1,187,638 | 21.312 | 24.843 | 23.315 |
| Resources | 0 | 4.919 | 4.945 | 4.945 |

## 1173 | Factor the two size regressions

Use --scan-audit followed by all four 1172 paths, all four 1163 paths
and Baseline/02-medium/0000.bin to 0010.bin individually. Validate
with py -B target-audit.py results/1173.csv. Untimed. Every option gets
the same 25% active gate, same 16 KiB selection and 534's scanner.
Change one dimension of the parser at a time. Positive values are extra
bytes relative to unfiltered 420, negative values are savings.

| File | 545 filter only | 546 longer key | 547 larger stride | 534 both |
|---|---:|---:|---:|---:|
| Clang | −575,302 | +352,731 | +237,601 | +1,171,981 |
| Excel | −970,786 | +7,987 | −321,639 | +643,921 |
| DXCompiler | −1,497,391 | −1,330,159 | −1,363,857 | −1,187,638 |

545 keeps the original six-byte key and stride two. 546 uses seven
bytes. 547 advances three on a short miss. The two size regressions
are from cheaper search overwhelming the transform savings. The
diagnostic counts sampled hits on sign-extended branch or RIP-relative
operands and duplicate displacements and targets in 4096-slot tables.
Of 207 filtered frames, all 17 with fewer than 768 sampled hits per
4 MiB grew with 534. Of 49 with at least 2048 hits only one grew.
The more expensive duplicate sketch is diagnostic only. These counts
skip overlaps, while the fast existing SIMD density calculation can
count overlapping hits. Validate the actual selector independently.


## 1174–1176 | Select the search budget from existing samples

548 and 550 sum the existing 384-position sample hits in active tiles.
Require the prior 25% coverage and six hits per 16 KiB averaged over
the entire frame, inactive tiles contributing zero. Otherwise use
420. 548 runs 534 whenever the gate passes. 550 keeps six key bytes
with stride three between six and eight average hits, and uses seven
key bytes with stride three at eight and up. No file identification,
additional side information or second compression. 549 and 551 are
unmeasured alternative cutoffs and search policies.

1174 follows 1171 with --density-full and --peak, using 420,534,548,550.
Measured in ms. Round trips and unfiltered byte identity verified.

| Medium | Bytes | Filtered | 1 encode | 1 decode | 20 encode | 20 decode |
|---|---:|---:|---:|---:|---:|---:|
| 420 | 245,639,380 | 0 | 1039.490 | 356.821 | 76.904 | 27.376 |
| 534 | 236,903,369 | 144 | 958.594 | 386.862 | 76.639 | 33.401 |
| 548 | 237,087,576 | 94 | 987.041 | 377.092 | 74.762 | 30.876 |
| 550 | 235,056,711 | 94 | 1013.298 | 381.406 | 77.145 | 30.845 |

548 saves 8,551,804 bytes. Encode time falls 5.05% and 2.78%, four
wins each. Decode time increases 5.68% and 12.79%, zero wins each.
Peak medium working set for 548 was 1832.641 / 1939.004 MiB, vs
1832.617 / 1939.109 MiB for 420. The combined 2.44 GB for 548 was
1,493,502,341 bytes, sum of medians 1566.097 / 613.898 ms on one
worker and 145.749 / 91.218 on 20. 550 saves another 2,030,865
bytes, giving up both encode speeds vs 548. Choose 548 for the
frozen gate given the priority on speed.

For 1175 use --density-check with the 1172 inputs in order. For 1176
use the following previously unused paths. Same local procedure as
1172. Run py -B target-check.py results/ID.csv. All 288 file round
trips verified. Consider these samples spent too. The compiler and
Office sets can have common code even across distinct files.

    C:\Program Files\Microsoft Office\root\Office16\WWLIB.DLL
    C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Tools\MSVC\14.44.35207\bin\Hostx64\x64\c2.dll
    C:\Program Files\Git\mingw64\bin\git-lfs.exe
    C:\Program Files\Google\Chrome\Application\159.0.8154.113\icudtl.dat

| Savings vs 420 | 534 | 548 | 550 |
|---|---:|---:|---:|
| Clang | −1,171,981 | 39,185 | 87,325 |
| Excel | −643,921 | 20,069 | 367,655 |
| DXCompiler | 1,187,638 | 1,182,674 | 1,182,674 |
| Resources | 0 | 0 | 0 |
| Word library | −63,110 | 93,626 | 161,201 |
| MSVC | 290,780 | 290,780 | 290,780 |
| Git LFS | 200,409 | 200,409 | 200,409 |
| ICU data | 0 | 0 | 0 |

On the second group 548 retained 6/15 Word frames, 2/3 MSVC frames,
1/3 Git LFS frames and zero ICU frames. Versus 420, all three binary
encode medians fell, and their decode medians rose. For example Word
went from 160.327 / 51.560 ms to 158.752 / 56.319 ms. The 550 result
was 154.862 / 54.461 ms on that file. Size protection trades some of
534's speed for stability. No universal guarantee follows.


## 1177 | Frozen Silesia result for 548

The driver and DLL now share filtered.hpp. The original address helper
moved to relocate.hpp. No change to the 548 decision or wrapper.
Use build-frontier.ps1 -StreamGate -ShortParser 548 -Segments with
the pinned object files. The DLL allocates a 4 MiB scratch per context.
SHA-256 b83f4b0d289af50a776228b608706e295f9af045e93d8153724ca2b29dc8f9f9.
Local stream-check.exe --cutoff next420.dll next548.dll gave 44 identical
frames, 88 cross-decodes and 44 bad digest rejections. These cases use
the common path. A 420 decoder cannot consume a transformed frame.
Run stream-check.exe next548.dll 548 W <Baseline/02-medium> at 1 and
20 workers. Both verified and gave 237,087,576 bytes as in 1174.
The rebuilt driver also passed its self-test and all 22,920 guard cases.

On the 265K use the exact Silesia recipe and SHA-256 values in README.md.
Check the input, executable and DLL before starting. Run only -efw3
once per worker count with the new DLL as fw.dll, preserving all other
baselines. Both commands succeeded, stderr empty, restored bytes checked
by the harness. The FW3 AST 948 label is fixed in lzbench.exe. Keep the
raw CSVs in results/1177 and the actual DLL ID in results/silesia.csv.

| Workers | Bytes | Encode MB/s | Decode MB/s | Needed speedup encode / decode |
|---|---:|---:|---:|---|
| 1 | 68,415,719 | 653.88 | 2,134.64 | >9.87% / >6.21% approximately |
| 20 | 68,415,719 | 6,719.75 | 22,635.98 | >43.17% / >9.82% approximately |

The strict target requires saving at least 2,979,415 more bytes.
Against the earlier 285, 548 closed 394,513 bytes or 11.69% of the
size gap. Its single-worker speeds increased while both parallel speeds
fell. Against 1064 all four observed speeds were higher, with 53,836
extra bytes. Comparisons across single runs on different occasions
cannot establish that timing changes are repeatable. No gate passed.

## Decision and next experiment

Keep 548 for the balanced control, 550 for size, 420 for faster
restoration and 1064 for production. Do not tune against Silesia or
rebuild the competitor baseline. The next large gap is parallel
encode throughput. Test the external worker scaling with fixed 4 MiB
frames on a mixed development workload, recording worker busy time,
last-wave idle time and per-frame sizes and times. Separate the cost
of sparse frames, scratch traffic, fast and slow cores and entropy
coding before changing the matcher again. Consult scaling.md and avoid
repeating previous weighted-queue tests without evidence of imbalance.

