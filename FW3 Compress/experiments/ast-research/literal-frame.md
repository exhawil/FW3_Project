# Mixed literal sections in the complete frame codec

1951–1960. Local Core i7-12700H, Windows x64 Clang with Alder Lake
tuning. Follow the [section replay](literal-plan.md). Keep the
original 1929, the application, Silesia and competitor timings intact.
All sizes include the frame headers, maps, dictionaries, span records,
entropy tables, command data and digest. The RAM harness defines the
4 MiB boundaries. Archive metadata and file I/O are outside this test.

## Algorithm and integrity

Use private tags 246/247 in a build without the separate historical
LAB_MINI protocol. Never deploy these IDs without an archive version.
1951 implements mode 4. Keep the original literal stream if the predicted
gain is strong. Store it raw when its maximum benefit is at most 1/32.
Otherwise run the two-state [planner](literal-plan.inc) only if the
initial estimated saving is at most 1/8. Charge each skipped byte 7.75
bits and each new interval 48 bits. Enforce a conservative final bound
before changing the token array. The tag and span decisions are internal.

The staged source can overlap the destination. Use the existing four
entropy lane buffers to hold the raw span prefix if its write may
overwrite input. Copy the complete prefix before reusing those lanes.
The new [reader](literal-frame.hpp) validates sorted spans, lengths,
counts and the declared residual size before decoding into the suffix of
its output buffer. Walk spans forward, moving each retained gap left and
writing raw bytes into the resulting hole. At each step the unread
suffix starts after the output cursor by exactly the remaining raw byte
count. The final gap needs no copy. Preserve the original 64-byte end
padding for speculative stores. Return the actual input length consumed
so the command reader starts at the correct address.

[1951](results/1951.csv) checks every one of 584 frames in four fixed
classes of 610,000,000 bytes. Reconcile every output size change with
the earlier mode 4 section replay, including unchanged non-private
frames. Verify both decoders on their own data, 584 rejections across
incompatible readers and 1,448 malformed packet rejections. The
[alias test](results/1952.csv) encodes all 8,731 sections with gaps
of 0, 1, 7, 61 and 1,024 bytes between the potential raw output and
the input at both edges of protected memory. Require identical bytes
to disjoint storage, exact consumed length and full original output.
The 484 mixed sections also test both edges at their exact compressed
length, with 5,808 truncations and 7,534 invalid descriptors including
758 overlaps. [1954](results/1954.csv) uses two contexts of the same
new DLL on 714 guarded capacity cases. There are 71 refusals.

|Class|1929 bytes|1951 bytes|Change|Smaller frames|Larger frames|
|---|---:|---:|---:|---:|---:|
|Easy|50,932,333|50,932,443|+110|1|4|
|Medium|229,791,438|229,785,535|−5,903|88|44|
|Hard|594,851,986|594,851,986|0|0|0|
|Random|610,001,898|610,001,898|0|0|0|
|Total|1,485,577,655|1,485,571,862|−5,793|89|48|

## Separate builds

[1953](results/1953.csv) uses one warmup, then four alternating pairs
on CPU 0 and six on 20 workers with automatic placement and FIFO.
Verify all 7,008 frame restores including warmup. Compare every repeated
encode to that arm's original packet. Independent median times in ms.
Percentage changes are medians of within-round ratios minus one.

|Class|Workers|Encode 1929|Encode 1951|Change|Restore 1929|Restore 1951|Change|Restore wins|
|---|---:|---:|---:|---:|---:|---:|---:|---:|
|Easy|1|548.920|541.926|−1.17%|223.861|217.076|−1.44%|3/4|
|Easy|20|63.973|64.676|+1.16%|37.919|37.231|−1.60%|4/6|
|Medium|1|1469.693|1526.211|+3.77%|566.379|539.770|−5.17%|4/4|
|Medium|20|191.203|189.452|−1.59%|69.165|68.140|−1.53%|4/6|

[1955](results/1955.csv) single observation per build and worker count,
process peak working set including the harness on medium. One worker
604.406 to 604.414 MiB, twenty 882.430 to 882.422 MiB. [1956](results/1956.csv)
replays the 85 files from 1949 to compare complete frames with the
previous section accounting. All lengths match the prediction. Total
5,320,961 to 5,319,747 bytes. Sums of per-file medians after warmup
and six alternating passes move from 36.9695 to 36.8608 ms encode
and 13.4096 to 12.7066 ms restore. This panel is a regression test.

## Separate the effect of a new binary from the packet choices

[1957](results/1957.csv) delays the score table until a section needs
the search. Derive the expansion lengths directly from the dictionary
mask. Keep the large search workspace in a separate function. The
default mode still reproduces every packet of 1951, with cross-decoding.
This particular identity driver counts no negative probes for tag 246.
The corruption checks are separate.

[1958](results/1958.csv) uses [one DLL](literal-policies.cpp), a common
reader, the same per-worker context and the same queue across the four
arms. Set policy before the timer. Compare the control to 1929 after
changing only its tag and mode 4 to 1951 byte for byte. Require each
packet to match its reference in every round. Restore and verify all
original bytes after each encode. Run one warmup and eight measured
rounds per arm per class and layout. The four balanced orders run
forward and then in reverse. 21,024 timed and warmup frame restores
in total. Exclude reference preparation and comparison from timing.

* 0 keeps the original literal packets.
* 1 uses only the whole-section raw decision.
* 4 uses the two thresholds and mixed spans as in 1951.
* 5 reduces the raw threshold to 1/64 and widens the search threshold
  to 1/6. All other prices and bounds stay fixed.

Paired percentage changes against 0. Negative means shorter time.
The final column sums per-frame worker cycles for each round before
taking the median paired change.

|Class|Workers|Operation|1|4|5|4 wins|5 wins|5 cycles|
|---|---:|---|---:|---:|---:|---:|---:|---:|
|Easy|1|Encode|−0.92%|−2.26%|−0.97%|7/8|4/8|−0.01%|
|Easy|1|Restore|−1.08%|−0.67%|−0.65%|5/8|5/8|−0.11%|
|Easy|20|Encode|−0.13%|−0.49%|−0.12%|5/8|4/8|+0.17%|
|Easy|20|Restore|+0.11%|−0.99%|−0.53%|5/8|6/8|−1.96%|
|Medium|1|Encode|+0.56%|−0.72%|+1.78%|5/8|2/8|+0.84%|
|Medium|1|Restore|−2.62%|−2.51%|−1.86%|6/8|4/8|−2.23%|
|Medium|20|Encode|−1.58%|−0.15%|+0.27%|4/8|4/8|+0.34%|
|Medium|20|Restore|+0.10%|+0.07%|+0.80%|4/8|3/8|+0.93%|

The separate-build medium encode penalty does not recur for mode 4.
The shared test also changes when workspace initialization runs. The
observed deltas cannot distinguish code placement from that change.
On medium both modes 4 and 5 beat control in seven of eight single-worker
restore cycle comparisons. Neither shows a parallel restore advantage.
Mode 1 alone adds 63,183 bytes on medium even with its similar single
restore gain. Its byte counts are checked against 1948 for every frame.

[1959](results/1959.csv) tests mode 5 over all four classes, including
584 wrong-reader and 1,448 malformed rejections. Easy is 50,931,847
bytes, medium 229,690,553, hard 594,851,986 and random 610,001,898.
Total 1,485,476,284 bytes. This saves 101,371 bytes vs 1929. The
single-worker medium encode increase is a reason to retain both arms.

## New input and decision

[1960](results/1960.csv) uses [67 files](results/hold1960.csv) with
51,350,838 input bytes. Exclude exact SHA-256 matches in earlier hold
manifests and check the source hashes before and after. Related files
are possible. CPU 0, one warmup and eight trials per arm per file,
changing starting order by file and buffer alignment by round. Use one
shared worker context, select policy before timing and verify every
packed and restored byte. Times are sums of per-file medians in ms.
Count a changed file only if its packet bytes differ from mode 0.

|Policy|Bytes|Changed|Encode|Restore|Encode change|Restore change|
|---|---:|---:|---:|---:|---:|---:|
|0|20,144,482|0|128.3870|45.5950|0|0|
|1|20,161,932|18|126.8384|44.5194|−1.21%|−2.36%|
|4|20,157,046|37|127.7644|44.1294|−0.49%|−3.21%|
|5|20,137,444|45|128.3560|44.0502|−0.02%|−3.39%|

Mode 5 saves 6,840 bytes on 24 DLLs and 198 on 24 libraries. Restore
time falls 3.48% on DLLs and 3.07% on libraries. Library encode rises
1.22%. No packet changes on the 19 headers. The DLLs contain 42,993,088
input bytes and dominate the result. Elapsed encode time is nearly
unchanged overall, while summed median encode cycles rise from 333.33 to
336.01 million. Do not assume a general win.

[1961](results/1961.csv) repeats alias tests with the lazy mask and
mode 5. 87,310 successful alias checks, 2,116 valid protected mixed
reads, 12,696 truncations and 16,482 damaged descriptors including
1,670 overlaps. [1962](results/1962.csv) repeats all 714 guarded
capacity cases with 71 refusals. [1963](results/1963.csv) measures
mode 4 and 5 in separate processes, with peaks including test buffers
of 604.422 and 604.426 MiB at one worker and 881.977 and 881.527 MiB
at twenty. One observation per condition.

Preserve 1929. Keep mode 5 for size and decode work and mode 4 as
the speed comparison. No promotion or Silesia claim. Next separate
the threshold effects with matched raw cutoffs and search windows.
Profile cost by eligible section before increasing search coverage.
The gap on hard inputs is unchanged.

## Replay

Use snapshots under Documents/FW3 Data/FW3 Compress/AST Bench/research1075.
Use Baseline in the parent folder. Numeric DLLs mean duo<ID>.dll.
Do not overwrite the original CSVs.

* 1951 and 1959 run rank<ID>.exe with Baseline, 1929 and the candidate
  (1951 or 1957). 1957 runs rank1835.exe with Baseline, 1951 and 1957.
* 1952 and 1961 run rank<ID>.exe with Baseline and 1929. Keep
  budget-reader.dll next to each driver.
* 1953 uses batch1953.exe with Baseline, 1929, 1951. 1958 uses
  batch1958.exe with Baseline, 1929, 1951, 1957. Convert stdout via
  joint-batch.py or match-mix.py respectively with the destination
  results/<ID>.csv and raw output path. 1958 also needs 1959.csv.
* 1954 runs rank1837.exe with 1951 twice. 1962 runs rank1962.exe
  with 1957 twice. 1955 uses mem1838.exe with Baseline, each of 1929
  and 1951, matching ID and worker count. For 1963 use mem1838.exe
  and mem1963.exe with 1957 and labels 19574 and 19575. Append in order
  at one then twenty workers under the 1838 header.
* 1956 uses rank1888.exe with 1929, 1951, 1951 and hold1949 paths.
  1960 uses rank1960.exe with 1957 and hold1960 paths.
* [literal-frame-check.ps1](literal-frame-check.ps1) checks snapshots,
  policy, size, order, panel and memory ledgers without retiming.
