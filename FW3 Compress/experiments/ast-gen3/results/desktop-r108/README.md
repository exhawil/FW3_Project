# Gen3 R108-113. Which packet may the next worker overwrite?

R107 (99e2c7f), Core Ultra 7 265K on NL Desktop. Same private DLL
for all scheduler trials. Only D213 / D214 also load the older R100
codec. A 610,000,000-byte file is assembled from 1,000 pieces outside
timing. Each arm performs one warm and four measured pack/unpack
runs per panel. Earlier arm alternates. Each archive and every restored
byte are checked outside timing. Each CLI timing includes process
startup, file I/O, flush and publication. Percentages give medians of
within-pair changes. A positive time change means slower.

## R108, tracing the R107 hard-file result

[D213](profile) and [D214](profile-reverse) swap DLL assignments.
The [component analysis](summary.txt) groups events by launch order
and checks each group and job against its process. Both trace
executables use arm 6. Label 0 is R100, 1 is R107. Times below are
milliseconds. The in-process clock ends after output commit, before
CSV reporting and process exit. Overlapping intervals do not add.

| Interval | R100 median | R107 median | Median paired difference |
| --- | ---: | ---: | ---: |
| Input reads | 58.76 | 59.08 | +0.010 |
| Group planning | 1.10 | 1.09 | +0.009 |
| Pool elapsed | 87.35 | 89.14 | +1.212 |
| Realignment | 15.87 | 15.80 | -0.168 |
| Worker time spent on coding, summed | 314.77 | 316.72 | -1.795 |
| Waiting on the previous writer, summed | 619.76 | 630.21 | +16.996 |
| WriteFile | 113.32 | 116.37 | +1.455 |
| Through commit | 145.76 | 149.94 | +1.110 |

R107 moved 591.91 MB for direct output. Only 3.52 ms of the
realignment lay after the previous writer and before submission,
including 2.33 ms at startup. The conceptual overlap estimate
excludes setup for the next submission. The prior 1.77% loss cannot
be attributed to the parser. Worker cycles fell in 5/8 pairs. The
longer write interval is the largest observed non-overlapping cost,
and fluctuates even though output length differs by only 382 bytes.

## File path experiments

* [D215](alloc) R109 requested NTFS allocation for each encoded
  group before sending it, leaving EOF to the regular writer. Hard
  cost 1.55%, random 1.22%. Both won once in four. Reject.
* [D216](align) R110 enabled parallel packet alignment from 25%
  of input size instead of 75%, retaining the 16 MiB moved threshold.
  Medium won all four pairs at -1.11%. The [D217](align-reverse)
  and [D219](align-confirm/combined.txt) confirmation lost on both
  medium (+0.60%) and DLL (+1.18%). Reject.
* [D218](fence) R111 replaced common progress notifications with
  a separate atomic per released position. Medium pack -0.02%,
  hard +1.05%, restores +2.12% and +0.73%. Reject.

## R112, match packet storage to expected work

At most one preceding group still owns packet views. After swapping
out the last four overlaps as before, let B be the number of blocked
slots. B through N-1 are immediately writable. 0 through B-1 become
available in that order. Rank current jobs with the existing weight
estimate, breaking ties by original job index. Assign the job of
rank i the allocation at (i+B) modulo N. This visits every allocation
exactly once. Transfer ownership without moving any packet bytes.
For each blocked allocation the release number stays equal to its
**previous** index plus one. Only the writer can publish that index.
Packet padding and writing still follow input order, the final owner
order is exactly the new job order, and the next group can repeat
the same rule. No extra packet buffers. The actual limit stays 52.

[D223](timeline/summary.txt) on medium compares the same instrumented
paths. Summed worker waiting fell from 397.71 to 339.63 thread-ms
and the pool intervals from 144.44 to 138.72 ms. The through-commit
median fell from 166.63 to 160.74 ms. Worker cycles rose from 5,626
to 5,664 million and the writer rose from 79.90 to 80.58 ms.
The time gain comes with more concurrent work. Only four pairs.

[D229](pages) queries complete 4 KiB pages inside the actual packet
buffers at the end of packing medium before freeing them. Both arms
allocated 29 buffers. Median resident pages went from 13,024.5 to
13,859.5, or 50.88 to 54.14 MiB. The difference is similar to the
peak working set change, though this snapshot is not the peak.
The same physical slot can hold packets of different sizes as orders
change. Ignore process timings from this diagnostic build.

R113 exchanged at most four allocations to reserve the latest
release positions for the lightest jobs. [D225](late) and
[D227](late-reverse) on medium saved 2.12% and cost 0.44% in peak
working set. Hard took 0.33% longer. [D228](late-more) plus D227
gave +0.36% on DLL. Random took 1.64% longer in four pairs.

## R112 decision

Adopt for Gen3 file packing. Use the [pooled measurements](totals.txt)
from D220, D221, D222, D224 and the D230 verification rebuild. The
two time columns show separate medians in ms. The percentages are
computed on individual pairs before taking medians.

| Panel | Pairs | R107 pack | R112 pack | Pack change | Faster packs | Unpack change |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Easy | 8 | 110.258 | 109.685 | -0.808% | 5 | -0.325% |
| Medium | 12 | 186.869 | 185.042 | -0.744% | 8 | +0.672% |
| Hard | 12 | 170.201 | 169.070 | -0.749% | 8 | -0.439% |
| Random | 8 | 158.575 | 155.184 | -0.900% | 6 | -0.994% |
| Independent DLLs | 12 | 181.653 | 180.349 | +0.248% | 5 | +3.272% |

All 52 measured pairs preserved identical archives and restored
every input byte. The four original panels improved in 27/40 pack
pairs. The effect is small and uncertain outside these tests.
Medium paid for the change in all 12 peak working set comparisons,
with pack medians of 273.924 and 277.531 MiB. DLL packing showed
no clear advantage. Reject R113 given its mixed results on hard
and random. No new file format or decoder changes.

[D231](decode/summary.txt) tests the apparent DLL decode loss.
The control encoded one 216,092,148-byte archive. Each executable
decoded that file once for warmup and 16 more times, alternating
which ran first. All 34 outputs matched all 610,000,000 bytes.
R112 won 10/16 pairs, with a median change of -1.357%. The split
was +1.954% when R107 went first and -2.596% when R112 went first.
The slowdown did not repeat in isolation. Do not infer a decoder
speedup or rule out an interaction with preceding pack I/O.

## Reproduction

* Start at 99e2c7f. Run each numbered Python transform with the
  Gen3 source directory and a fresh scratch path as arguments.
  Compile main.cpp there with clang-cl /O2 /clang:-O3
  /clang:-march=x86-64-v3 /DNDEBUG /DROUTE_FILE=6 /std:c++20
  /EHsc /MD /utf-8 /DNOMINMAX and include the Gen3 and xxhash
  directories. Link with link.exe. The R112 verification rebuild
  has .text SHA256
  B1D7975C0C604F0827834A84D7597FBBC7655CAFF8AB539ACE248B9D83F68A63.
* Use R81 lead81.exe with R107 route.dll and the R82 io-pairs
  protocol. For D213/214 use trace-pack.py on R107 and place one
  copy beside each DLL. Use --per-arm only for these two jobs.
  Create groups.csv and jobs.csv with the headers from R72 and run
  io-pairs in their directory. Run stats.py profile profile-reverse.
  The driver writes times.csv. For D223 run order112.py on the
  instrumented tree and compare with the original trace on medium.
  For D229 run pages.py before order112.py, keeping the generated
  main.cpp. Use resident.py on the two files in pages.
* Reverse folders swap the two executable arguments. Compare the
  610 MB DLL stream using the R76 independent.ps1 recipe. Its source
  manifest matched the earlier independent stream. Use totals.py
  for the combined results. [Inventory](inventory.txt) covers binaries
  and scripts. No payloads are included.
* For D231 run decode.py with the output C++ file path. Compile with
  clang-cl /O2 /MT /std:c++20 /EHsc /DNOMINMAX and link psapi.lib.
  Use the same independent.ps1 recipe with this driver, lead81.exe
  and the rebuilt review112.exe. Run decode-stats.py on the result.
* D226 [checks](checks) used the revised pipeline-check.cpp compiled
  with MSVC ASan /O2 /Zi /std:c++20 /arch:AVX2 /MD for each candidate.
  The test varies input lengths, checks the exact release number of
  each reused range, uniqueness of release numbers, disjoint new
  ranges and previous sentinels across all 2,401 adjacent job counts.
  Read-ahead, early close, short-read recovery and both release CLI
  round-trip suites passed. No changes to Gen1, Gen2, the installed
  application or the frozen Silesia comparison.
