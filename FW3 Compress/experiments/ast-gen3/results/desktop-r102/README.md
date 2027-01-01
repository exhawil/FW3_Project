# Gen3 R102-107. Reuse of the most recent distance

R100 at dfeecb9 is the control throughout, except the direct R105 /
R107 packet check. NL Desktop, Core Ultra 7 265K. The Gen3 parser
operates on the ordinary (573), address-filtered (650) and text
(420) routes. No filename, dataset or user setting affects the policy.

## R102, measure adjacent positions

[Earlier study](../../../ast-research/history.md) 1154 changed the
position of the first repeat test or issued it early. Here the +2
test keeps priority and both table candidates still get their chance.
Only a failed pair can use a new candidate. [D196](shadow) instruments
the miss branch and retains R100's packet stream. A first launch used
the wrong driver name and exited before running. The corrected launch
used the paired82.exe already in that job. Use [audit102.py](audit102.py)
for exact counter definitions. Counts are correlated, and overlapping
matches or later decisions invalidate additive savings estimates.

* Routes 0/1/2 denote 573/650/420. Continuation 0 is the initial
  pair. Kinds 0/1/2 test recent distances r0/r1/r2, omitting duplicate
  distances. The miss field includes out-of-range offsets. The four
  position fields count matches of at least four bytes at +1/+3/+4/+5.
  Bytes sums lengths at +5. For r0, overlap counts +5 matches that
  can extend back at least one byte and dist sums the extension up to
  two bytes. For r1/r2, overlap counts a match at +0.
* Kind 3 partitions r0. One is the +1 count, three and four count
  +3/+4 without +5 respectively, five counts +5 without +4. Overlap
  and bytes count +3 and +4 respectively together with +5. Dist is
  a check that +2 never survived. For initial mapped misses on medium
  there are 195,962 matches at +1 among 8,950,858 misses. Ordinary
  has 121,850 in 4,459,755. Mapped has 520,192 at +3 but 382,970
  also match +5, which the next probe would normally catch.

## Screen

610 MB medium, one warm pair and four measured pairs per worker
count unless specified. Alternate which encoder goes first. Times
are medians of candidate/control changes per pair. Positive is slower.
R105 and R107 rows combine both driver assignments.

| Desktop | Trial | Bytes saved | Pack 1 | Pack 20 |
| --- | --- | ---: | ---: | ---: |
| [D197](one) | R103, +1 via low three XOR bytes then preceding byte on mapped | 317,717 | +0.61% | -4.81% |
| [D198](three) | R104, +3 from the mapped XOR | 36,784 | -0.29% | +2.64% |
| [D200](both-reverse), [D202](both) | R105, direct four-byte +1 check on ordinary and mapped, 10 pairs | 527,742 | +1.67% | +4.68% |
| [D201](combo-reverse) | R106, +1 and +3 on mapped | 372,588 | +1.66% | +0.55% |
| [D204](shift), [D205](shift-reverse) | R107, shared XOR, 12 pairs | 527,742 | +0.25% | -0.27% |

R103's serial loss also appeared on [511 EXEs](exe103), with a
2.44% cost for 105,812 bytes saved. R104 recovered few additional
bytes because the next probe already covers most of the runs. Adding
the two tests in R106 saved less than R105. The second source check
in R105 did not need to be a separate load. [D203](dual) verifies
strict packet equality across R105 and R107 on medium. In that
four-pair comparison the new encoder took 0.64% less serial time but
3.53% more parallel time. [R100 comparisons](ram.txt) include
both orders. In particular the first R107 parallel result (-3.46%)
did not repeat (+1.28%). A general speedup is not established.

## Why the two positions share one word

In the [initial probe](../../route-recent.inc), XOR eight input bytes
starting at p+1 with the bytes at the most recent distance. Test
bits 8 through 39 for the previous p+2 repeat. Its mismatch position
comes from a trailing zero count on the top seven bytes. If all seven
match, extend from p+9. A mapped repeat with a competing left tag
needs one extra comparison at p+9 to keep the R95 twelve-byte decision.
The original backward check at p+1 is now the low byte of the XOR.

At the frame boundary where only +2 is in range, load from +2, shift
left by eight, and set bit zero to forbid a +1 hit. With neither in
range use a nonzero sentinel in both fields. The caller requires 12
readable bytes at p. No relative source load may cross the left edge.
The [fallback](../../route-fallback.inc) sees only misses of the
ordinary and mapped initial repeat and both table probes. If the low
32 bits are zero the match begins at p+1 and ends exactly at p+5.
Another equal byte at p+5 would have satisfied the earlier p+2 check.
Emit the existing distance without changing the distance history.
The dictionary writes, continuation rules and the text path remain
unchanged. No per-frame allocation or format field is added.

[D207](checks) uses an [ASan scalar oracle](oracle.cpp) for the actual
two include fragments, including the table-miss fallback. Compare
the six initial/continuation and route combinations at exact right
bounds, overlap distances through the left edge and lengths 12 to 49.
3,219,360 comparisons include 43,184 longer table wins and 257,294
four-byte fallbacks. The scalar check assumes a table miss if the
first fragment declines. Full runs exercise the real intervening table
checks. Ownership, pipeline, SIMD, CLI tail and rejection suites passed.
The clean and incremental DLL .text SHA256 is
867169EB02858292CB1ADB0726E0D620766A3A9E2893583376B61E911794F4F4.

## File and validation results

[D208 and D209](combined.txt) alternate order and reverse both
the file panel order and executable assignment. Eight measured pairs
per panel. Sizes include stream framing. Timings include process and
file costs. No multi-file metadata. Peaks are medians of measured
working sets in MiB. The DLLs are both 3,226,112 bytes.

| Stream | R107 minus R100 bytes | Pack | Unpack | Pack peak R100 to R107 |
| --- | ---: | ---: | ---: | ---: |
| Easy | -199 | +0.02% | +0.96% | 229.80 to 229.81 |
| Medium | -527,742 | -0.68% | -0.38% | 273.94 to 273.71 |
| Hard | -382 | +1.90% | -0.77% | 328.84 to 330.17 |
| Random | 0 | -2.59% | +0.65% | 294.75 to 294.78 |
| DLL | -505,357 | -0.09% | +0.29% | 313.10 to 312.49 |

[D199 / D206](exe.txt) reused the R90 manifest for 511 executable
files, 203,281,688 bytes. R107 saved 143,118 bytes. Pack changed
-0.73% on one worker and +0.15% on 20. After freezing the code,
[D210](native.txt) tested a separate 276,319,744-byte stream of 142
.NET Framework native images. The archive went from 83,599,871 to
83,421,990 bytes. Serial packing changed -0.07%, parallel +2.50%.
Parallel restore changed -0.60%. Both datasets have 12 measured
pairs per worker count. Only hashes and sizes return from the
desktop. This validates the effect on code, not on general text.

## Decision

Adopt R107 for density in the private Gen3 encoder. No panel grew,
and the savings on medium, DLL, EXE and native images persist across
worker counts or assignments. Keep the original decoder. R100 remains
available at dfeecb9. No new Silesia measurement or installed app change.

Hard packing lost all eight initial CLI pairs. A targeted repeat
[D211](hard) / [D212](hard-reverse) used the D208 CLI recipe on
03-hard only after six RAM pairs at each worker count. The eight
additional file pairs changed -0.10%, four wins. Across all sixteen,
pack changed +1.77% with four wins and unpack -0.47%. In RAM on hard,
12 pairs gave +1.05% on one worker but -1.64% on 20 (nine wins).
The regression in the combined file runs remains unresolved. Separate
I/O wait, planner and worker time before changing the match policy
again. The 20-worker native image cost also needs attention.

## Reproduction

1. Build the R100 control using route-build.ps1 at dfeecb9. Use
   [build.ps1](build.ps1) with Control pointing to that build directory
   and fresh Scratch per trial. Trial names are the Python file stems
   audit102, short103, short104, short105, short106 and dual107.
   Each transform was replayed against R100 and the generated sources
   matched. The clean R107 build uses the current route-build.ps1.
2. [R82 driver](../desktop-r82/paired.cpp), installed 1.1.77 decoder,
   control.dll and route.dll paths, dataset path, workers, measured
   pairs. D196 uses one worker and zero pairs. Save stderr as
   counts-PANEL.csv and run normalize.py on its folder. Use the
   strict driver for D196 and D203 (the latter compares against R105)
   and PER_ARM for different encodings. Each measured arm must match
   its warm packets, and all decoded bytes are compared to source.
   Alternate execution order within trials. Folders ending in reverse
   also swap the two DLL arguments. Run ram.py for aggregate RAM results.
3. Repeat R90 exe.ps1 with paired87.exe for D199 and D206. The source
   list matches the R90 EXE manifest. For D210 use native.ps1 instead
   and also exclude the D206 hashes. The other excluded digests come
   from validation-files.csv, D130's independent DLLs and the R82
   training list. Use exe.py with the two EXE directories and native.py
   with the native directory. Use the D168 driver recipe for D207 with
   oracle.cpp compiled by MSVC /O2 /fsanitize=address /Zi /std:c++20
   /EHsc /MD /arch:AVX2 and the private Gen3 directory on the include path.
4. D208 and D209 use io-pairs.exe --per-arm with R81 lead81.exe and
   one route.dll per directory. Use the R76 independent.ps1 DLL recipe.
   Each process packs or unpacks one stream. Use the R82 cli.py with
   panels and reversed, in that order. [Inventory](inventory.txt)
   records transferred code hashes. No input payloads are stored here.
