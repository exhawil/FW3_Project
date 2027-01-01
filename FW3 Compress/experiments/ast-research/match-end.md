# Finding the end of a match with bounded vector reads

1890–1905. Local i7-12700H, Windows x64, Clang targeting Alder Lake.
All variants retain the experimental [1860](pin.md) packet syntax.
Four fixed 610,000,000-byte development classes, at most 4 MiB per RAM
frame, including maps, checksums, models and all emitted headers.
The harness supplies frame boundaries. Disk I/O and file metadata are
outside these measurements. No installer, desktop, competitor or
Silesia runs.

## Separate frequency normalization from the model

[1890](results/1890.csv) enables only CHANNEL_VEC on the 1860 format.
The preceding [1881 trial](channel.md) simultaneously changed the
length contexts. This test holds them fixed. [1891](results/1891.csv)
median paired encode time changes are +1.27% and −2.59% on easy and
medium with one worker, −1.04% and +0.60% with 20 workers. Medium
parallel worker cycles rise 1.64%. The normalization kernel produces
identical results but has no consistent speed advantage. Leave it off
for the next comparison. An unchanged decoder also measures 3.29%
slower in single-worker medium wall time, with +0.94% cycles, so
differences of this order deserve caution.

## Where the new search spends its time

[1763](route.md) attributed 66–73% of compression time to Slot,
including token and literal issue. [1134](collisions.md) reused the
verification XOR to extend the match, losing time. Here the verified
prefix remains untouched. Start a new bounded scan at its end in all
three cases, recent-distance, hash match and immediate chained match.
Preserve every table access, search decision, left extension and
distance update. Compare bytes up to the end of the current block.
The earlier match source starts farther back in the same frame, so this bound
protects both loads even when ranges overlap.

[match-end.hpp](match-end.hpp) uses an equality mask and the index of
its first zero bit. The 64-byte variant issues two independent 32-byte
comparisons and checks both masks before deciding whether to continue.
The 16-byte variant puts a stop bit in position 16. A tail shorter
than one vector uses bounded 8-byte words and a byte loop. No
caller-supplied padding or cross-block access. The new scanner
replaces ZSTD_count in [these three paths](scout.inc) only.

[1892](results/1892.csv) rotates eight specializations within one
instrumented DLL, with three passes per frame on CPU 0. Match every
packet to 1860, restore each and check the source bytes. Medians of
the three pass totals in ms, with no separate warmup. Slot includes
all the work of the search loop. Full encode includes instrumentation.

|Mode|First width / continuation|Easy Slot|Easy full|Medium Slot|Medium full|
|---|---|---:|---:|---:|---:|
|0|Original|398.421|546.552|940.015|1425.496|
|1|8 inline|376.121|521.818|915.724|1399.473|
|2|16 inline|360.152|507.451|898.387|1379.837|
|3|32 inline|344.607|491.199|893.097|1376.449|
|4|8 separate|373.336|520.493|922.300|1405.306|
|5|16 separate|356.505|505.555|897.446|1379.138|
|6|32 separate|336.686|483.158|888.814|1371.358|
|7|64 separate|327.460|472.177|907.504|1387.300|

Group the same frames by the [1833 search audit](miss.md). For the
110 seven-byte text frames, mode 7 takes 255.379 ms in Slot vs
263.647 with mode 6. On the 88 regular and 94 normalized frames mode
6 takes 417.707 and 544.060 ms vs 425.788 and 553.004 for mode 7.
Choose 7 only for the existing seven-byte policy and 6 otherwise.
The choice is compile-time per parser, independent of file names
and frame identities.

[1893](results/1893.csv) tests 9,980,488 comparisons with inaccessible
guard pages, varying distance 1 through 80 and length 0 through 132,
including every possible first mismatch and all-equal matches. Also
test selected offsets in 128 KiB matches at four distances. The guard
checks run in a separate executable. They do not time the codec.

## Full frames without timing hooks

[1894](results/1894.csv) combines modes 6 and 7. [1900](results/1900.csv)
uses mode 7 only on the text policy, retaining the original search
elsewhere. All three fixed candidates including 1890 reproduce every
byte of 1860 across 584 packets and 2.44 GB of input. Both readers
decode the other writer's packets. Each candidate rejects 1,156
corruption and truncation probes. Packed total 1,485,577,655 bytes.

Each batch alternates the control and candidate. One warmup per
configuration, four timed single-core pairs and six 20-worker pairs.
7,008 verified restores per batch. Percentages are medians of paired
changes in elapsed time. The baseline and candidate columns are
separate medians, so their ratio can differ from the paired statistic.
Cycle figures sum worker cycles per pass.

|Trial|Class|Workers|1860 encode ms|Trial encode ms|Encode Δ|Encode cycle Δ|Restore Δ|
|---|---|---:|---:|---:|---:|---:|---:|
|[1895](results/1895.csv)|Easy|1|558.743|502.556|−10.35%|−9.87%|−1.78%|
|1895|Easy|20|63.782|59.466|−6.12%|−6.62%|−0.18%|
|1895|Medium|1|1424.997|1418.357|−0.57%|−0.45%|−0.03%|
|1895|Medium|20|177.844|186.217|+5.45%|+6.62%|+0.48%|
|[1901](results/1901.csv)|Easy|1|560.218|511.517|−8.69%|−8.58%|−1.18%|
|1901|Easy|20|65.517|63.810|−4.88%|−8.66%|−1.06%|
|1901|Medium|1|1429.169|1439.262|+0.91%|+0.47%|+3.36%|
|1901|Medium|20|176.981|176.650|+0.23%|−0.40%|+0.86%|

The 1894 medium parallel encoder loses in all six pairs in elapsed
time and cycles despite winning in the instrumented single-core
screen. Wider loads may fetch more cache lines for short matches.
There are no hardware counter measurements of that effect here.
1900 avoids the large observed regression and wins all four easy
single-core pairs and five of six parallel pairs. Its medium
single-core restore takes longer on all four trials despite no
decoder source change. Keep that observation in the comparison.
The trials cannot distinguish layout, machine load and other effects.

## Additional validation

[1896](results/1896.csv) compares 1860, 1890 and 1894. [1902](results/1902.csv)
compares 1860 and 1900. Each uses 714 guarded buffers, including
71 capacity refusals. [1897](results/1897.csv) and [1903](results/1903.csv)
measure fresh process peak working sets on medium including input and
harness buffers. One observation per cell. At 1 / 20 workers 1894
uses 604.422 / 882.359 MiB vs 604.406 / 881.895 MiB. In a separate
run 1900 uses 604.395 / 882.258 MiB vs 604.414 / 882.219 MiB.

[Panel A](results/hold1898.csv) contains 97 files, 37,979,874 bytes.
[Panel B](results/hold1904.csv) contains 117 files, 33,682,678 bytes,
including JS, JSON and XML sources. The two
panels exclude SHA-256 values in all preceding hold manifests. Related
software families can recur. Each file fits one frame. The fixed
candidate must reproduce control bytes at all tested output offsets
and restore every byte. Sum the single-core per-file medians of six
alternating trials after warmup. Each row compares its own control.

|Run|Panel|Trial|Bytes, identical|1860 encode ms|Trial encode ms|1860 restore ms|Trial restore ms|
|---|---|---|---:|---:|---:|---:|---:|
|[1898](results/1898.csv)|A|1890|11,551,433|79.061|78.573|29.130|29.331|
|[1899](results/1899.csv)|A|1894|11,551,433|80.021|76.755|29.633|29.447|
|[1904](results/1904.csv)|B|1900|9,959,427|70.211|69.727|25.379|25.603|
|[1905](results/1905.csv)|B|1894|9,959,427|70.119|67.322|25.479|25.486|

1894 saves 4.08% and 3.99% in single-worker encode on the two new
panels. 1900 saves 0.69% on B overall and 6.08% on its 32 headers.
The new panels do not test parallel throughput. Retain 1894 for single
worker studies and 1900 as a parallel candidate. Keep 1860 available
as a fixed control. Do not promote either variant to production.

The next test should distinguish instruction layout effects from
the cost of extra reads. Compare the three extension policies in a
single uninstrumented binary with the same decoder and rotated
parallel scheduling. Measure crossing cache lines on the first
match probe separately from throughput. Never change compressed
bytes according to the worker count.

## Replay

Use the numeric snapshots under Documents/FW3 Data/FW3 Compress/AST
Bench/research1075. Baseline refers to the adjacent fixed input panel.
Use the numbered DLLs in the order below. Save stdout as
results/<ID>.csv except for the batch drivers.

* 1890, 1894 and 1900 run rank1835.exe with Baseline, 1860 and the trial.
  1891, 1895 and 1901 use batch<ID>.exe with those same arguments. Write
  <ID>.raw and convert with joint-batch.py results/<ID>.csv <ID>.raw.
* 1892 runs rank1764.exe with Baseline, 1860 and 1892. The driver
  uses route-screen.cpp without the MISS_PHASE driver flag. The
  codec itself retains the 1860 continuation rule. 1893 runs
  rank1893.exe without arguments.
* 1896 runs rank1837.exe with 1860, 1890, 1894. For 1897 use the
  1838 header and mem1838.exe with Baseline, DLL, ID and workers.
  Append in the same DLL order, for one worker and then twenty.
* 1898 and 1899 run rank1888.exe with 1860, trial (1890 or 1894),
  1860 and the paths from hold1898.csv in order. Check the recorded
  hashes before and after. Use the saved panel for replay. The initial
  selection used joint-hold.ps1.
* Repeat 1896 and 1897 as 1902 and 1903 with 1860 and 1900 only.
  For 1904 and 1905 replay hold1904.csv as above with 1900 and 1894
  respectively. The initial selection used joint-hold.ps1 -TextMix.
* Run match-check.ps1 for DLL hashes, snapshot consistency, mode
  ordering, result validation and summaries. The checker reads the
  stored results without rerunning the benchmarks.
