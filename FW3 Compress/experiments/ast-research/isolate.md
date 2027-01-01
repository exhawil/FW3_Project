# Linked readers on identical inputs

1928–1936. Follow [the reader tests](restore.md). This is a RAM codec
experiment on the i7-12700H. Keep the desktop, Silesia, external baselines,
production encoder and installer unchanged. Use the fixed 610,000,000-byte
development classes, 1,000 files per class. The harness supplies block
boundaries. Include all emitted bytes for each block of up to 4 MiB.

## Separate code generation from the test sequence

1927 showed an easy single-worker gain within a shared DLL. That run
also removed compression between timed restores. Test each reader in its
own DLL with both sequences. The encoder configuration is constant.
Use [cmd-native.cpp](cmd-native.cpp) to move the reader into a separate
function in the two new builds. Both use a compile-time check against
the exact policy used in 1927. The packed variant combines transition
and bypass widths and uses a rate table. There is no run-time choice
inside these four readers.

|Build|Reader|Call site|Linked code bytes|
|---|---|---|---:|
|1911|Original|Compiler default|2,096,022|
|1920|Packed + lookup|Compiler default|2,096,086|
|1928|Original|Separate function|2,095,590|
|1929|Packed + lookup|Separate function|2,095,510|

[1932](results/1932.csv) records SHA-256 of each DLL and the virtual
length and hash of its .text section. All four differ. The separate
functions change the generated binaries. Other functions can also
change under link-time optimization. This does not identify a specific
instruction, alignment or cache effect as the cause of a timing change.

[1928](results/1928.csv) and [1929](results/1929.csv) each match all
584 reference frames of 1911 across the four classes, a total of
1,485,577,655 bytes. Each pair cross-decodes and rejects all 1,156
truncations and corruptions.

## Four-way tests

[reader-modules.cpp](reader-modules.cpp) uses four independent contexts
per worker and the same input, packed and restore buffers. Before timing,
1911 generates and verifies all reference packets. Use one worker on CPU
0 or 20 with automatic placement, FIFO. Exclude file I/O, output poisoning
and byte comparison from elapsed time. The four orders are 0132, 1203,
2310 and 3021 in table order above. After a warmup in the first order,
run all four orders forward and backward. Compare every restored byte on
each run. Both tests include 21,024 verified frame restores each including
warmup. Column times are separate medians in ms. Changes are medians of
eight within-round time ratios minus one. Negative means faster.

[1930](results/1930.csv) restores precomputed packets with no interleaved
encoding. The last two columns isolate the packed policy between the two
separate functions and measure the combined change against 1911.

|Class|Workers|1911|1920|1928|1929|1929 vs 1928|1929 vs 1911|
|---|---:|---:|---:|---:|---:|---:|---:|
|Easy|1|241.774|237.560|242.831|238.104|−4.06%|−1.57%|
|Easy|20|38.267|38.397|37.871|38.050|+0.77%|−0.24%|
|Medium|1|614.983|607.493|618.541|604.719|−3.27%|−1.94%|
|Medium|20|70.610|70.954|71.784|71.454|−1.21%|+0.35%|

With one worker 1929 beats 1928 in seven of eight rounds on each class
and beats 1911 in six. The easy 7.67% improvement from the shared DLL
does not carry through at that magnitude. Parallel comparisons against
1911 split five to three on easy and four to four on medium.

[1931](results/1931.csv) compresses before every restore. Check every
compressed byte against 1911 outside the timer. Use separate timers for
encoding and restoring. Time changes in the encoder, which has the same
source policy, help interpret dispersion across binaries and runs.

|Class|Workers|Operation|1911|1920|1928|1929|1929 vs 1928|1929 vs 1911|
|---|---:|---|---:|---:|---:|---:|---:|---:|
|Easy|1|Encode|611.632|569.844|579.929|578.138|−0.17%|−3.62%|
|Easy|1|Restore|243.859|238.681|238.932|233.144|−4.05%|−2.77%|
|Easy|20|Encode|69.050|67.403|68.265|69.152|+2.70%|+0.32%|
|Easy|20|Restore|38.176|38.193|37.988|38.339|+1.17%|−0.37%|
|Medium|1|Encode|1737.552|1585.936|1598.283|1595.621|+0.19%|−8.24%|
|Medium|1|Restore|619.895|618.346|613.967|599.082|−2.32%|−2.09%|
|Medium|20|Encode|195.665|197.846|197.935|199.330|+0.61%|+1.46%|
|Medium|20|Restore|72.770|71.514|72.416|72.605|+0.90%|+0.38%|

Against 1911 the single-worker restore gain has the same direction in
both sequences. Paired cycle changes for 1929 on easy and medium are
−1.85% and −2.05% in 1930 and −1.28% and −1.24% in 1931. On twenty
workers both restore comparisons in 1931 split four to four. There is
no consistent parallel benefit. The 1920 vs 1911 restore regression
in 1921 also varies across runs.

On medium, **all three** other builds beat 1911 in eight of eight
single-worker encode comparisons by 7.60–9.50% in paired time. The reader
does not run during that timer. Separate binaries and workspaces can
move the result. Do not credit this to a faster encoder. The 1929 vs
1928 single-worker encode change stays within 0.2% on both classes.
The four-way run does not randomize DLL or context allocation order.

## Integrity and independent files

[1933](results/1933.csv) checks 714 guarded capacities, including 71
refusals, across 1911, 1928 and 1929. [1934](results/1934.csv) measures
medium in separate processes with the benchmark buffers included.
Peak working set for 1911 and 1929 is 604.422 and 604.418 MiB at one
worker, 881.352 and 881.395 MiB at twenty. One observation each.
[1935](results/1935.csv) verifies 768 sections on protected pages,
3,834 rejections, 6,128 single-bit changes checked against an independent
reader, 171 full frames and 393 rejection probes on 131 private frames.

[1936](results/1936.csv) compares 1911 and 1929 on [96 files](results/hold1936.csv),
18,870,576 bytes split across 32 DLLs, 32 headers and 32 libraries.
No SHA-256 overlaps earlier hold manifests. Related source trees can recur.
Verify input hashes before and after. One warmup and six alternating
passes per file on one worker. Both produce the same 6,357,679 bytes.
Sums of per-file medians move from 42.218 to 42.258 ms encode (+0.09%)
and from 15.188 to 14.744 ms restore (−2.92%). Restore cycles fall from
40.429 to 39.566 million. All three categories improve in restore time.
DLLs account for 0.395 of the 0.444 ms saved.

Keep 1929 as a single-worker research candidate with 1911 as control.
There is no demonstrated parallel win or improvement in size from the
reader. The next research target is literal reconstruction on medium.
Track the cost outside command reading and copying, including inverse
transforms and integrity. Preserve verification and the reference bytes.
For the cumulative class breakdown see [development sizes](mix.md#cumulative-size-on-the-fixed-development-panel).
The latest Silesia result is still [1177](inverse.md), a different build.

## Replay

Use the numeric snapshots in Documents/FW3 Data/FW3 Compress/AST Bench/research1075
and the adjacent Baseline folder on the local machine. Keep replay output
separate from the archived CSVs. DLL IDs below refer to duo<ID>.dll.

* 1928 and 1929 use br<ID>.cmd and rank1835.exe with Baseline, 1911
  and the tested DLL. Build in independent scratch folders.
* 1930 and 1931 both run batch1930.exe with Baseline, 1911, 1920, 1928,
  1929, then 1 for restore only or 0 for both operations. Convert stdout
  with match-mix.py results/<ID>.csv <ID>.raw alongside 1860.csv.
* 1932 uses code-sections.py with the folder containing the four DLLs.
* 1933 uses rank1837.exe with 1911, 1928 and 1929. For 1934 use
  mem1838.exe with Baseline, DLL, ID and worker count. Append in table
  order at one then twenty workers to the header of 1838.csv.
* 1935 runs rank1935.exe with 1929. 1936 runs rank1888.exe with 1911,
  1929, 1911 and the paths in hold1936.csv, originally selected by
  joint-hold.ps1 -TextMix. Verify SHA-256 before and after.
* [isolate-check.ps1](isolate-check.ps1) verifies snapshots and results
  without launching a new benchmark. [isolate-progress.py](isolate-progress.py)
  reconciles the development totals directly with 1088 and computes
  the Silesia gaps from 1177 only. It makes no throughput comparison
  between machines.
