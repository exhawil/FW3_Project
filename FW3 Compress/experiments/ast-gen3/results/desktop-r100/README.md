# Gen3 R100 and R101 on NL Desktop

Control 08d8b09 (R99). Core Ultra 7 265K. Private Gen3 research DLL.
The address transform, match finder, compressed format and inverse
code are unchanged. All runs here used the desktop. No Silesia runs.

## R100 selected for startup

The [transition constructor](../../route-transition.inc) creates
65,536 entries once at DLL load. Each entry contains three 10-bit
fields, one for each incoming overlap. R99 decoded all three paths
from scratch for every mask. R100 starts with an empty string. Its
only output is the incoming overlap. A k-position suffix records k
keep bits followed by two bits of spill. Prepending a position shifts
that entire result up one bit. With zero incoming overlap keep bit 0
and select the suffix by the population of the new two-bit marker.
With incoming overlap 1 or 2 suppress bit 0 and take suffix 0 or 1.
Expand each suffix into four adjacent entries, processing suffixes
in descending order to reuse storage. This takes 21,845 expansions.
Memory for the table remains 256 KiB. DLL size increased from
3,224,576 to 3,226,112 bytes.

[start.cpp](start.cpp) checks all 196,608 transitions against scalar
traversal, including unreachable markers. Pin the calling thread to
CPU 0, alternate DLL order, drop two warm pairs and use 40 measured
pairs per run. D188 and D191 measure the incremental and clean builds
respectively. Both have .text SHA256
EE8CB44BFDD81D56C369D2752A9C7978FDAD7A51BF7050CA2986F3326B731C09.
The measured time includes LoadLibrary but excludes process launch
and FreeLibrary. Each load follows a complete unload. Files are warm.

| Run | R99 median | R100 median | Median paired change | Faster pairs |
| --- | ---: | ---: | ---: | ---: |
| D188 [first](dp/start.csv) | 1.182 ms | 0.685 ms | -41.42% | 40/40 |
| D191 [clean](clean-load/start.csv) | 1.212 ms | 0.693 ms | -42.24% | 40/40 |

D193 [short.ps1](short.ps1) includes fresh process creation, file I/O
and process exit for every operation. Use the first 64 or 512 KiB of
02-medium/0000.bin, two warm and 24 measured pairs, alternating order.
Compare the entire archives to each other and both restores to source
using fc /b after each pair. One sample at each size limits inference.

| Size | Archive bytes | Pack R99 to R100 ms | Paired change | Faster | Unpack paired change |
| --- | ---: | ---: | ---: | ---: | ---: |
| 64 KiB | 65,604 | 17.579 to 17.507 | -2.97% | 16/24 | +1.24% |
| 512 KiB | 103,390 | 19.002 to 18.178 | -3.90% | 22/24 | +0.56% |

The columns give separate medians and the median of within-pair
changes. They can differ. No evidence of faster CLI unpacking.

## Steady-state checks

D192 [clean](clean) and D195 [reversed](clean-reverse) swap the DLLs
and dataset order. For each 610,000,000-byte stream and worker count
run one warm and four measured pairs per order. The [paired driver](../desktop-r82/paired.cpp)
excludes DLL loading and file I/O. It compares all packets to the
control and checks restored bytes against the input. See [ram.txt](ram.txt).
All 160 R100/control rows passed, including warmups.

| Input | Bytes | Pack 1 worker | Pack 20 workers | Unpack 1 worker | Unpack 20 workers |
| --- | ---: | ---: | ---: | ---: | ---: |
| Easy | 50,816,845 | +0.15% | +2.94% | +0.28% | +2.13% |
| Medium | 221,422,751 | +0.17% | +0.20% | +0.46% | -0.12% |
| Hard | 591,908,338 | +1.17% | -3.52% | +0.49% | -2.46% |
| Random | 610,003,624 | -1.32% | +2.02% | +3.26% | +3.22% |

Positive means longer. Steady-state timings are mixed. The initializer
runs before these timers start. Code placement and system variation
remain possible influences. No sustained throughput claim.
D194 [checks](checks) repeated the scalar oracle, ownership, pipeline,
core and the two CLI boundary and rejection suites. No changes to the
installed application or any Gen1 or Gen2 source.

## R101 deferred

D185 [profile](profile) times the current encoder using steady_clock.
The 5,834 medium sections cover 177,321,560 literal bytes. Of 145.35 ms
inside the writer, scanning with histogram takes 86.84 ms, code-tree
creation 11.00 ms and bit emission 40.10 ms. On easy these three costs
are 7.49, 4.22 and 3.85 ms. Counts include instrumentation overhead.
D186 and D187 rotate method order per section and check the exact token
sequence and 320 frequencies against the original on all 8,639 sections.
These screens time one pass, with 8 KiB and larger also reported separately.

* D186 [mix](mix) method 0 is control. 1 to 3 count shuffled lanes
  with 8, 4 or 1 banks and compensate padding in bin zero. These cost
  33 to 40% on medium. Methods 4 to 7 count 2, 4, 6 or 7 previously
  emitted symbols before each new group if available. Six saved
  5.75% on medium but cost 1% on easy. Seven cost 68.5% on medium.
  Methods 8 to 10 drain the count backlog every 256, 1024 or 4096
  bytes. None saved 1% on medium.
* D187 [groups](groups) method 0 is control. Count 4 to 6 symbols
  per 8 bytes (1 to 3), 9 to 14 per 16 (4 to 9), or 22 to 28 per
  32 (10 to 16). Four per 8 saved 5.91% on medium and 3.33% on easy.
* D189 [combined](final) and D190 [swapped](final-reverse) test
  that method plus the initializer against R99, six measured pairs
  per order. On one worker, medium wins 11/12 but saves only 0.157%
  and easy wins 3/12 with a 0.210% regression. At 20 workers easy
  changes from +3.95% to -5.30% across the two orders. These data
  do not isolate the contribution over R100. Keep the original
  histogram. A future trial should compare directly against R100.

## Reproduction

* Run route-build.ps1 in a new scratch directory for each revision.
  For D185, D186, D187 or D189/190 start at R99 and run audit.py,
  mix.py, groups.py or combined.py respectively with the private
  experiments/ast-research directory as argument after copying the
  headers and before compiling. The scripts were replayed and the
  generated headers checked against the measured ones.
* Use the R82 paired driver without PER_ARM, installed 1.1.77 decoder,
  control and trial DLLs, panel directory, worker count and rounds.
  Zero rounds and one worker for instrumented runs. Save stderr as
  counts-PANEL.csv in profile, mix or groups and run normalize.py on
  that folder to label the eight reused counter slots. Use ram.py to
  aggregate full runs. Names final and final-reverse denote R101.
* Compile start.cpp with clang-cl /O2 /MT /std:c++20 /EHsc and
  link.exe, pass control.dll and route.dll from the current directory.
  For short.ps1 place the R81 lead81.exe in a fresh working directory
  beside the candidate route.dll and an identical CLI in ref beside
  the control route.dll. Pass a source path and an existing output
  directory. Run start.py to aggregate both experiments.
  [Transferred file hashes](inventory.txt).
