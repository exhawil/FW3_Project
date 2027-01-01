# Moving weak literal intervals out of the code stream

1946–1950. Local i7-12700H, CPU 0, RAM. This is a **section-level**
experiment on verified 1929 packets. The earlier [reader study](literal-replay.md)
did not demonstrate a repeatable advantage on complete frames. Here the
algorithm changes the emitted representation. Isolate it from the original
reader. No application, Silesia, desktop, installer or archive changes.

## First test the opportunity

Use the actual lengths of the 320 canonical codes and the one-, two- or
three-byte symbol expansions. Form groups of 64 consecutive symbols. For
each group, keep the cheaper path ending in coded or raw form. Continuing
a raw interval is free of further metadata. Starting one costs 48 bits
for position and length. The last partial group stays coded. Compare two
prices for a raw byte, eight bits or 7.75 to favor skipping work. Restore
the minimum-cost path by tracing the two predecessor bits per group.
Use real bytes to decide whether to keep the result. The dynamic program
does not optimize lane padding or rebuild the tree after removal.

[1946](results/1946.csv) decodes a packed section to obtain the exact
code costs, preserves the original canonical tree, removes the chosen
symbols, packs the remaining four streams and interleaves stored spans
with their expansion. Every tested reconstruction must reproduce the
original literals and consume the exact coded section. Count every mode
byte, raw byte, offset, length, table, lane terminator and frame dictionary.
Surrounding frame and command bytes are outside these measurements.
One warmup and four timed rotations. Preparation runs once before timing
the repeated restores and includes allocating the prototype buffers.

|Medium method|Bytes vs control|Additional bypass bytes|Raw runs|Preparation ms|Restore ms|Paired change|
|---|---:|---:|---:|---:|---:|---:|
|Original|0|0|0|0|164.841|0|
|Size only|−198,024|7,125,993|5,224|1399.013|154.824|−6.21%|
|Whole sections with at most 1/32 gain|+63,248|5,230,652|0|21.035|156.472|−4.70%|
|Prefer raw for weak gains|−143,961|11,335,491|8,024|1438.331|151.777|−9.14%|

The reparse is too expensive to ship. The 0 ms control is an existing
packet. It incurs no extra analysis. This is not a measurement of encode
time. On easy the three changes add 576, 523 and 2,057 bytes.

## Use the existing symbols before bit emission

[literal-plan.inc](literal-plan.inc) runs in the direct writer immediately
after the codebook and bit budget are available. A 32-bit table entry
contains the code width and expansion length. Accumulate 64 at once
without carry between fields. Reuse the token array by compacting the
retained symbols in place. Store runs before the remaining section.
Require an upper bound including four lane endings. Never emit into
an overlapping source buffer in this prototype.

[literal-writer.cpp](literal-writer.cpp) rebuilds the dictionary from
the literals, verifies every dictionary byte against the frame and checks
the original writer against the stored packets. Timings cover scanning,
building tables, planning and packing or restoring the section. Dictionary
training and opening, file I/O, comparing bytes and surrounding frame
processing are outside these timers. 1947 varies equivalent training
routines and uses one extra mode byte per section in modes 2–4. 1948
uses the same training routine for all arms and bit 21 of the non-raw
token count for mixed sections. Ordinary counts cannot exceed 131,072.
Each mixed section carries the declared size, flagged span count,
three-byte position, three-byte length and bytes for each span, then
a full coded residual. This marker belongs only to the experimental
syntax. The old reader cannot interpret it.

|ID|Decision|
|---|---|
|0|Reference 1929 writer and reader|
|1|Store the whole section if the upper bound on gain is at most 1/32|
|2|Minimize bytes with the two-state search|
|3|Apply 1 first, then price raw bytes at 7.75 bits in the search|
|4|Apply 3 but skip the search when the initial estimated gain exceeds 1/8|

One warmup and five timed passes, rotating the starting arm each time.
Times are medians of pass sums. Percentages are paired median time changes.
[1947](results/1947.csv) mode 4 costs 153 extra bytes on medium with
encode −1.08% and restore −4.43%. [1948](results/1948.csv) verifies the
marker saves exactly one byte per eligible section in every split arm
and keeps the same count of mixed sections on every frame.

|1948 medium|Total literal bytes|Change|Mixed sections|Encode ms|Change|Restore ms|Change|
|---|---:|---:|---:|---:|---:|---:|---:|
|0|152,682,377|0|0|196.133|0|149.077|0|
|1|152,745,560|+63,183|0|194.953|−0.56%|144.673|−2.64%|
|2|152,478,435|−203,942|1,693|223.362|+14.03%|145.022|−2.18%|
|3|152,590,538|−91,839|2,116|220.387|+12.01%|140.724|−5.79%|
|4|152,676,474|−5,903|475|195.099|+0.02%|141.329|−5.43%|

On easy mode 4 uses nine mixed sections, adds 110 bytes and changes
encode/restore by +0.05%/−0.78%. The 5,793 bytes saved across both
classes are small. A new frame identifier or other overhead in a complete
codec must be counted again before making a claim about archive sizes.

## Independent files and corruption checks

[1949](results/1949.csv) verifies [85 files](results/hold1949.csv),
32 DLLs, 32 headers and 21 libraries totalling 15,858,427 bytes.
No exact SHA-256 overlaps earlier hold manifests. Check hashes before
and after. Direct file inputs can still be related to earlier sources.
The original full frames total 5,320,961 bytes. Five files have no
eligible route. On the remaining 80 files with 168 sections, mode 4
uses six mixed sections, saves 1,214 bytes and moves median encode
4.838 to 4.946 ms (+2.22% paired), restore 3.728 to 3.610 ms (−3.17%).
Mode 2 saves 6,138 bytes but costs 15.41% in encode. Small times and
few mixed sections limit generalization.

[1950](results/1950.csv) tightens checks for adjacent, overlapping,
short and out-of-bounds spans and raw residuals. Replay the 4,334
mixed sections in modes 2–4 at both protected input and output edges.
All 8,668 valid reads compare exactly. Reject 52,008 truncations and
49,602 damaged headers or records including 6,262 overlaps.

Keep 1929 as control. Candidate 4 merits full-frame evaluation. Its
scratch cost, ability to compact safely with aliased input and output,
throughput on twenty workers, digest checks and whole-frame rejection
behavior are open. Next use a bounded workspace only when a split wins
and measure the cost of staging. No extrapolation to Silesia.

## Replay

Use the archived drivers under Documents/FW3 Data/FW3 Compress/AST Bench/research1075.
Supply Baseline and duo1929.dll to rank<ID>.exe with budget-reader.dll
present. For 1949 use rank1948.exe with those arguments followed by the
manifest paths. Keep each numbered folder and raw output separate.
Run [literal-plan-check.ps1](literal-plan-check.ps1) for saved-result
checks and [literal-check.ps1](literal-check.ps1) for the earlier
section and full-frame comparisons.
