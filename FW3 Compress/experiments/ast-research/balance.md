# Predicting restore cost without scanning the payload

1792–1800. Same 1765 packets, Windows i7-12700H, [finish](finish.md)
protocol. In-memory 4 MiB framing supplied by the bench. File I/O and
independent byte comparisons are outside the timer. Reordering is inside.
No changes to the shipping codecs, archives, desktop or Silesia. No
extra frame bytes or external model needed for restoration.

## Calibration

[1792](results/1792.csv) measures every 1765 packet in one fixed core
and a 20-worker FIFO run, seven trials after warmup. The response is the
median thread cycle count per frame, not elapsed wall time. Use frames
0–95 per class for least squares and the last 50 to check residuals.
The split is for diagnostics within development data. Frames can share
source files. Check counts against the [output ledger](results/1776.csv)
and [independent command reader](results/1777.csv). Cross-check all
9,344 restores. Error is the sum of absolute residuals divided by
the sum of observed cycles on the 200 reserved frames.

|Inputs to the diagnostic fit|One worker|20 workers|
|---|---:|---:|
|Previous weight times one scale|34.38%|31.47%|
|Raw bytes by method family and non-sparse packed size|38.58%|22.03%|
|Add sparse record count and mapped tile bytes|17.24%|12.99%|
|Also use private commands and literal token counts|3.97%|10.35%|

Single worker median million cycles by class are 4.11, 10.00, 1.22
and 0.71. At 20 workers the corresponding frame medians are 12.51,
22.86, 13.91 and 10.22. In particular the hard and random sets
are much closer to easy during parallel execution. Scheduling cannot
assume that dispatching all sparse work together is cheap.

## Measuring the estimate itself

[1793](results/1793.csv) walks the body of 238 and 239. Check the
token counts from Wide descriptors and the private command counts
from a full walk against the independent ledger, then approximate
the command count by subtracting estimated literal bytes from the
body size and dividing the remainder by three. Other methods use
no private counts. Compare both walks in alternating order per frame.
The first build printed a size_t mode with an unsigned format.
Correct the type and use the corrected run only.

Warm medians of summed walk times, first of five passes omitted,
are 1.018 and 2.219 ms for exact easy and medium. The approximation
takes 0.039 and 0.039 ms. A rounded cycle model using raw size,
sparse count, map coverage, commands and tokens gives one-worker
errors of 3.75% exact and 6.36% approximate, 20-worker errors of
10.04% and 10.06%. This isolated test reads hot descriptors. Test
the entire queue before choosing.

[1794](results/1794.csv) compares FIFO, the old cost sort, approximate
parallel and approximate single-cycle order. The previous cost was
raw/8 plus min(packed,raw/2) except on sparse frames, which only
paid raw/8. Every dispatch test from here uses a balanced four-arm
rotation for twelve passes after warmup. Check all restored bytes,
the input packet buffers and order permutations. Each time change
is the median paired difference in percent. For aggregates, sum the
layout times for the same trial first. The four development classes
are timed separately. Mixed tests also reuse those files. They cover
the 51-frame interleaving from [finish](finish.md) and 39, 57 and
146 frames cycling all four classes in that order from file zero.

In the actual queue the parallel estimate takes 0.538 ms on easy,
0.737 ms on medium. The warm isolated cost understates the issue.
The parallel estimate reduces medium last-minus-median finish from
2.727 to 1.709 ms but increases wall time by 3.39%. The full-class
aggregate costs 1.37% more, mixed 2.51% more. The single-cycle
estimate loses 1.49% and 5.03%. Reject following block descriptors
during dispatch. 45,604 frame restores.

## Only sort the end

[1795](results/1795.csv) compares FIFO and the previous sort with
two schedules using only the leading frame bytes. For a sparse frame
score raw/8 + 32 times the record count. For standard 175 frames
at least three quarters of original size score 3 raw/16. For others
add 4096 times the number of mapped tiles to the old weight. These
are relative priorities only. Compare sorting all frames with sorting
just the final two waves of worker-sized work. Ties preserve order.
The preceding work stays interleaved when the input was interleaved.

|Layout|FIFO|Previous sort|Full new sort|Last two waves|
|---|---:|---:|---:|---:|
|Easy|35.915|36.202|35.840|35.831|
|Medium|66.046|65.813|67.597|66.987|
|Hard|41.609|41.718|41.520|41.777|
|Random|28.541|28.663|28.741|28.475|
|Three classes, 51 frames|17.559|16.383|17.117|16.477|
|Four classes, 39|11.357|10.764|10.899|10.937|
|Four classes, 57|15.756|15.551|15.522|15.065|
|Four classes, 146|40.365|40.686|41.437|38.529|

Median ms, 45,604 restores. Medium planning falls to 8.95 µs in
the last mode. Its paired aggregate rises 0.62% on the four single
classes but falls 4.37% vs FIFO and 2.99% vs the old sort on the
four mixed layouts, 12/12 wins in both comparisons. Full new sorting
loses 2.79% on the 146-frame mix even though the finish spread is
small. For this run the mean absolute deviation relative to the mean
over the last 40 priorities is 2.8–9.5% in each individual class,
54.2–61.2% for the mixes. Test a fixed one-quarter threshold between
these ranges and avoid changing homogeneous queues.

[1796](results/1796.csv) compares FIFO, the previous sort, sorting
the last two waves and the same tail order only when deviation
exceeds 25%. Run all four individual classes, then all 24 layouts
of [1791](finish.md) starting after the first file. Match every
frame size and outer tag to that previous run. The threshold skips
all four single classes. 114,608 frame restores. Median sums of ms
and paired changes follow.

|Layouts|FIFO|Previous|Tail|Auto|Auto vs FIFO|Auto vs previous|
|---|---:|---:|---:|---:|---:|---:|
|Individual classes|171.966|172.308|171.993|171.750|−0.13%, 7/12|−0.20%, 8/12|
|24 mixes|552.716|536.057|533.577|531.062|−3.95%, 12/12|−1.18%, 10/12|

These mixes reuse development inputs with overlapping offsets. For
example auto costs 1.24% on 23 frames rotating medium/hard/random.
Do not expect all short queues to win.

## Separate file sample and bounded workspace

[1797](results/1797.csv) selects [467 files](results/hold1797.csv)
with different hashes from prior numbered hold manifests. Android SDK,
.NET and installed build tools supply native files, text and packaged
content. Read them as data only. Concatenate by group in manifest
order and take as many full 4 MiB frames as the shortest group permits
(up to 30). Here this gives 25 per group, 300 MiB total. Unused
suffixes are outside the measurement. Check the hashes before and
after. The same 143,885,531 compressed bytes recur in three orders.
Byte-check the packets after each permutation and every restored
frame. Mixed order cycles among groups. Shuffling uses seed 1797.
Treat this sample as spent after 1797.

|Order|FIFO ms|Previous ms|Tail ms|Auto ms|Auto vs FIFO|
|---|---:|---:|---:|---:|---:|
|Grouped|24.503|23.958|24.024|23.944|−1.10%, 8/12|
|Mixed|24.306|24.020|22.980|23.149|−3.03%, 8/12|
|Shuffled|24.554|24.031|23.410|23.226|−5.31%, 12/12|

Across these three runs auto cuts the paired sum by 2.82% vs FIFO
and 2.73% vs the previous sort with 11/12 wins in each comparison.
11,700 restores. Modes 2 and 3 have the same order whenever the
gate is active. Differences then include run variability.

[balance-tail.hpp](balance-tail.hpp) is the standalone C++20 variant.
It takes bounded packet views and stores only the last two waves of
priority/index pairs. Prepare before dispatch, share read-only across
workers. Outside the tail the slot itself is the frame index. No
external dependencies or new packet fields. Supply lengths from the
archive index. Decoding remains responsible for validation. With a
single worker or enough workers to cover the entire queue it reads
no headers. The reference benchmark still allocates full order and
measurement vectors for comparisons.

[1798](results/1798.csv) checks 1,755 leading views against a guard
page and 6,656 batch shapes at widths from 0 through 128. The selected
sequence matches a separate stable sort, with 4,004 active reorderings.
At 20 workers the new vector holds at most 640 bytes of entries in
this build. This excludes vector object, allocator overhead, call
stack and the existing input, output and worker pool.

[1799](results/1799.csv) routes the queue cursor directly through
the bounded order. The shuffled order of 1797 is reused below. CPU 0
for one worker and automatic placement for the rest. 31,200 restores
including grouped and mixed order at 20 workers.

|Workers|FIFO ms|Auto ms|Paired time change|Wins|Auto plan µs|
|---|---:|---:|---:|---:|---:|
|1|135.567|135.923|+0.42%|5/12|0.10|
|4|39.822|38.578|−3.10%|11/12|1.70|
|8|27.101|25.448|−5.46%|11/12|5.90|
|12|24.367|23.344|−4.00%|10/12|2.80|
|16|24.422|23.313|−4.22%|10/12|3.80|
|20|24.846|23.398|−5.25%|10/12|6.00|

The one-worker dispatch stays in the original order. At 20 workers
the grouped order costs 0.77% more vs FIFO (5/12 wins), mixed is
3.21% faster (10/12). Aggregate across the three orders is 1.91%
faster vs FIFO (9/12) and 0.17% slower vs the previous full sort
(6/12). No reliable advantage over the old sort in this aggregate.

[1800](results/1800.csv) repeats 1796 with the bounded implementation
in the work queue. Of 114,608 byte-checked restores the four individual
classes keep the identity order under the automatic policy. Aggregate
paired time against FIFO differs by +0.02%. The 24 mixed layouts drop
3.72% vs FIFO in 12/12 trial sums, 0.95% vs the previous full sort
in 8/12. The medians of the FIFO, old, ungated and automatic sums are
555.015, 538.145, 534.391 and 532.684 ms respectively. The four mix
families improve against FIFO by 3.46%, 3.63%, 3.45% and 4.87%.
Order-specific wins can coexist with small losses in individual runs.

Keep the bounded end-of-queue policy as a research candidate for mixed
restores. Preserve FIFO as a control and use the automatic policy only
as a separate arm in future engine comparisons. This improves neither
packet density nor single-thread compression. The next codec work
should target the cost of matching and command formation, with both
the parallel queue and codec timing reported separately. No inference
to the frozen Silesia target.

## Replay

Use [run.md](run.md) and the numbered snapshots in AST Bench/research1075.
Run lab<ID>.cmd then balance<ID>.exe. Use Baseline and duo1765.dll
as arguments, with the exceptions below. Save stdout as <ID>.raw.
Pass the target results/<ID>.csv path and then the raw path to the
validator. To recheck a CSV omit the raw argument.

* 1792 uses balance-fit.py. 1793 writes CSV directly and uses
  balance-probe.py with just the result CSV. The count and token
  comparisons use 1776 and 1777 as references.
* 1794–1797 and 1799–1800 use balance-check.py. Check 1796 and
  1800 against the prior 1791 sizes. For 1795 onward the fields
  many and one both store the leading-header score. The actual
  ordering, including the gate, is checked against rank.
* 1797 and 1799 take files<ID>.txt then the DLL. Use the archived
  manifest order. Each line has 0 for native, 1 for text or 2 for
  packed, a space, then the absolute file path, UTF-8 without BOM.
  The sample was originally selected with balance-hold.ps1. Check
  hashes before and after. The same files are needed for replay.
* 1798 takes no arguments. Redirect to CSV directly. Use
  balance-check.py with that CSV path only.
