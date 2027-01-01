# Gen3 R90–95, short repeats that hide longer matches

Control R88 at 809d391. Core Ultra 7 265K, NL Desktop. This work
only affects the private Gen3 experiment. The earlier
[price study](../../../ast-research/selection.md) found that comparing
every competing match could increase serial time by 41%. The new
experiment uses the reach of a cheap repeat to limit the comparison.

## Shadow measurements

[D159](shadow/summary.txt) observes the ordinary, mapped and text
routes (0, 1, 2). Each observation starts from a recent-offset hit.
Reach counts bytes from the probe p to the first mismatch, including
the two skipped bytes. Bins 0 to 3 mean 6, 7–9, 10–15, 16 or more.
On medium, 4,860,981 out of 8,744,949 had a valid alternative with a
different distance. 1,279,726 had one that ended later. The sum of
these local advances was 24,722,121 bytes. **These overlap.** They
cannot be summed into a projected archive reduction.

The pay count of 915,161 charges the actual tier-10 length residual
widths and the explicit distance residual, including tape history
discounts, against a hypothetical six bits per literal avoided.
The residual column sums positive additional widths of the chosen
alternatives. Margin sums positive local estimates in bits. Symbol
prices, subsequent command choices and compression of those literals
are not known at the time. Only the complete encoder can decide
whether an experiment saves space.

[D161](sides/summary.txt) separates the two slots on initial hits.
On mapped input for reach 7–9, 106,648 left candidates extended at
least four bytes farther, covering 9,462,352 extra bytes. For right
candidates these numbers were 86,970 and 2,944,592. The right slot
also returned the same previous distance 469,726 times, against just
17 on the left. The sides can overlap and each counts the original
hit. On text neither side has a similar advantage. Both diagnostic
runs kept the R88 packet stream byte-identical.

## Experiments

Time columns are median paired percentage changes on the medium RAM
panel. Negative is faster. Each timed pair alternates first encoder.
All sizes include stream and group metadata.

| Run | Change | Bytes saved | Serial | 20 workers |
|---|---|---:|---:|---:|
| [D160 R91](both) | On short initial repeats, test both candidates for a four-byte advance | 496,045 | +3.780% | −1.013% |
| [D162 R93](left) | On mapped input, test only the left candidate for 12 matching bytes | 280,458 | +0.696% | −0.189% |
| [D163 R94](early-reverse) | Check for a mismatch at bytes 6 through 9 before extending the recent match | 280,458 | +0.313% | −0.079% |
| [D164](word) and [D165](word-reverse) R95 | Reuse the eight-byte XOR for both tests and locate a short mismatch with a bit scan | 280,458 | +0.050% | +0.265% |

R91 also saved 108,345 bytes on easy but took 3.885% longer at 20
workers. R93–95 preserve the original nonmapped policy. The
initial probe has 12 readable bytes. A valid recent offset allows
eight bytes at p+2−offset. A low word of zero in the XOR proves a
four-byte match. A nonzero high word means that this match ends
before p+10. The occupied left slot precedes p. After checking
its tag, compare all 12 bytes before using that distance. Update
history as for any other table hit. The continuation probes still
use R88. No new persistent state or format fields.

## Decision and checks

Adopt R95 for density in Gen3. Speed is mixed. In particular the medium
file pack cost increased 1.20% and DLL file restore cost increased
3.11%. No general speedup is established. All percentages below are
medians of ratios within each pair, not ratios of independent medians.

| Input | R88 bytes | R95 bytes | Pack | Restore |
|---|---:|---:|---:|---:|
| Easy | 50,816,845 | 50,816,845 | −2.24% | −2.41% |
| Medium | 221,703,209 | 221,422,751 | +1.20% | −0.77% |
| Hard | 591,908,338 | 591,908,338 | +0.78% | +0.48% |
| Random | 610,003,624 | 610,003,624 | −0.25% | −0.24% |
| Independent DLLs | 216,892,616 | 216,597,505 | −0.92% | +3.11% |

[D166](panels) and [D167](reversed) compare the same 20-worker file CLI
with different route.dll builds. D167 reversed panel and encoder order
for the four fixed panels and reversed encoder order on DLLs. Each
session used one warmup and four timed pairs per panel. Each panel
is one 610,000,000-byte stream assembled before timing. All 100 file
restores were byte-exact. [Peak and time medians](combined.txt) include
the two DLL restore outliers at 249.32 and 246.41 ms. D170 used the
same DLL input for 16 RAM pairs at 20 workers. Restore medians were
48.05 and 48.66 ms with a paired change of +0.36%. The file outlier
cause remains unresolved. Both DLL manifests matched D130.

D169 tested a new [EXE panel](exe/sources.csv) after fixing the
candidate. The 511 distinct Windows executables totaled 203,281,688
bytes. Their hashes excluded the previous validation list, D130 DLLs
and D148 training inputs. The compressed stream shrank from 79,103,326
to 79,003,663 bytes. [RAM results](ram.txt) cover both encoder orders.
Serial and parallel pack changed +0.19% and −1.83% on that panel.
The four original datasets are not an independent validation set.

All 332 driver rows across these trials include byte comparisons after
restore, including warmups, controls and rejected experiments. Each
encoder also checks its output against its own reference bytes.
The diagnostic trials compare packets across both encoders.
[D168](checks) ran the R88 check suite with the clean R95 DLL and a
[scalar oracle](oracle.cpp) against the actual private parser fragment.
It compared 2,146,240 decisions including 43,184 longer replacements.
MSVC ASan covered the oracle and test executables, not the production
optimizer build of the private DLL. No installer or Silesia result changes.

## Reproduce

1. Build R88 via route-build.ps1 from 809d391. Use its output as
   Control and a fresh Scratch directory per Trial in [build.ps1](build.ps1).
   Each trial script patches a private copy. The current Gen3
   route-build.ps1 directly produces the clean adopted encoder.
   D166 used incremental code, D167–170 a clean build. Both code
   sections hashed to 54F2402E8489704AD9A061A3B01D6A84DB60661831B43A9B08E2BE06157760D6.
   [Inventory](inventory.txt) records the staged file hashes.
2. Use the [paired driver](../desktop-r82/paired.cpp) as in R82.
   The two diagnostics use a single worker and zero timed pairs.
   Capture stderr, labeling its eight counters as in probe.py for
   D159 and side.py for D161. Only CSV headings were relabeled.
   For R91 and R93–95 use PER_ARM (paired87.exe), with 4, 4, 5,
   then 4 and 6 timed pairs respectively. Reverse the two DLL arguments
   for D163 and D165. Run the R82 summarize.py with --per-arm.
3. Use io-pairs.exe with --per-arm, R81 CLI arm 6, each encoder in
   its own directory. Use the R76 independent.ps1 input recipe for DLLs.
   Run python ../desktop-r82/cli.py panels reversed. Build oracle.cpp
   as owned-check.cpp with the Gen3 directory on the include path.
4. For D169 run exe.ps1 with the installed decoder, paired87.exe,
   R88 control.dll, R95 route.dll and a one-column sha256 exclude.csv
   as described above. Run dll.ps1 for D170 with validation-files.csv.
   Use fresh scratch and output folders. Initialize sources.csv with
   file,sha256,bytes before dll.ps1. Run python ram.py on the results.
   The input file contents and generated binaries stay outside Git.
