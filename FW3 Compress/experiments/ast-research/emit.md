# Who searches, who codes, and what the encoder costs

1526–1533. Local i7-12700H. RAM frames up to 4 MiB. No desktop use,
competitor reruns, Silesia tuning, production edits or installer changes.
1528 is an experimental build with the same private format as 1521.

## Three different denominators

**Input processed by our own search.** [source-scope.py](source-scope.py)
recomputes the [1064 input ledger](short.md) from [1383](results/1383.csv).
Count the AST references first and the retained FW3 search on the remainder.
That covers 735,974,836 of 2,440,000,000 bytes (30.16%). Excluding
1,114,200,294 AST Store bytes gives 55.51%. Including the modified
upstream search would raise the share of all input to 47.82%. These
are measurements of a specific production control. The separate Orbit
experiment and 1528 do not form one tested pipeline.

**Encoded output.** [1533](results/1533.csv) runs 1528, restores each
packet, checks the original bytes, parses each block and reconciles every
field with [1500](results/1500.csv) and [1521](results/1521.csv).
Tags 224 and 225 carry local commands. Other tags keep their prior
accounting. Verify that the only size change comes from commands.

|Class|Direct|AST coded|Standard coded|Framing|AST / coded|AST / all output|
|---|---:|---:|---:|---:|---:|---:|
|Easy|73,348|49,670,443|1,390,854|18,997|97.28%|97.10%|
|Medium|7,173,000|223,295,349|162,751|25,157|99.93%|96.81%|
|Hard|590,920,581|2,373,156|1,552,729|5,520|60.45%|0.40%|
|Random|610,000,000|0|0|1,898|undefined|0%|
|All|1,208,166,929|275,338,948|3,106,334|51,572|98.88%|18.52%|

The local total includes 116,246,607 bytes of commands and 159,092,341
of coded literals, dictionaries and sparse records. The denominator
for the 98.88% result is 278,445,282 bytes. Framing includes digest,
raw section headers and maps. The harness supplies frame lengths.
The search, parser, state management, some literal coding, block and
frame processing still depend on upstream code. The ANS and prefix
codes draw on established methods. This measures the format of the
emitted bytes. It cannot establish algorithmic novelty or credit for
size reduction. See [the 1489 accounting](quarter.md).

**Implementation sample.** Run `py -B source-scope.py` in the checkout
with the pinned dependencies. The selected 20 local C++ translation
units have 3,365 nonblank lines (1,477 for archive, preprocessing and
I/O, 1,888 for engine and integration). The 27 upstream C files in
the sample have 27,691. This rough inventory includes comments and
unused functions. It excludes headers, generated bodies, build logic,
research variants and header-only dependencies. The sample cannot
determine a source authorship percentage or the share of machine code
that runs. The executable installed on a particular PC was not inspected.

## Where the time went

[1526](results/1526.csv) measures 1521 with thread-local counters.
[1527](results/1527.csv) adds three related changes. Precompute the
state transition threshold as an additive carry and store each rate
in four bytes. Resolve the three recent distance ranks with conditional
updates. Process two commands per iteration with independent states.
Combine each command's extra bits and masked transitions into a single
stack store when their total is at most 56 bits. Seven pending bits
still fit in the 64-bit accumulator. Keep two pushes for longer values.

CPU 0, one warmup and three measurements per frame. Check all packed
bytes against 1521 and compare all restored bytes. Sum frame medians,
ms. Durations are diagnostic. Each build ran separately and clock
calls add overhead. Model read and symbol extraction are included in
the command read time.

|Stage|Easy 1526|Easy 1527|Medium 1526|Medium 1527|
|---|---:|---:|---:|---:|
|Rank, lengths, histograms|72.16|71.94|169.53|166.56|
|Build models|25.09|25.13|29.77|29.46|
|Reverse bit emission|89.96|71.54|187.07|148.08|
|Read commands|89.67|89.54|166.14|164.39|
|Resolve distances|18.21|18.75|65.59|66.68|
|Copy literals and matches|131.24|131.26|190.83|189.52|

The write stage fell 20.5% and 20.8%. These runs do not isolate the
gain of each individual edit. No scratch fallback occurred in 11,492
write calls per pass. Retain the buffer for tight destinations.

## Full path and decision

1528 disables counters and shares the thread-local command workspace
with the literal model and encoder. During decoding the live literal
buffer has its own aligned prefix before the command workspace.
[1528](results/1528.csv) reproduces all 584 packets from independently
regenerated sections. Total 1,486,663,783 bytes. Require truncated and
digest-damaged packets to fail. [1529](results/1529.csv) rotates 1489,
1521 and 1528 with one warmup per configuration. Check 9,636 restores,
byte-identical packets between the two direct writers and 584 extra
cross-reads. Three single-worker and six parallel trials. Times are
medians in ms. Changes are medians of paired time ratios vs 1521.

|Set|Workers|Op|1489|1521|1528|Change|
|---|---:|---|---:|---:|---:|---:|
|Easy|1|Encode|569.71|643.19|640.45|−0.43%|
|Easy|1|Decode|223.80|291.87|290.68|−0.41%|
|Easy|20|Encode|62.63|70.33|68.72|−1.80%|
|Easy|20|Decode|35.81|36.43|36.89|+1.31%|
|Medium|1|Encode|1515.26|1604.71|1659.34|+2.69%|
|Medium|1|Decode|521.65|668.50|677.89|+2.20%|
|Medium|20|Encode|179.49|198.77|196.60|−2.07%|
|Medium|20|Decode|64.94|75.65|78.60|+0.97%|

* [1530](results/1530.csv) fresh processes, medium, one observation each.
  Peak working set 605.672 to 604.402 MiB at one worker, 893.715 to
  885.758 MiB at twenty. The latter remains above 1489 at 876.930 MiB.
* [1531](results/1531.csv) guarded tests cover 768 section restores,
  3,834 required failures, 6,128 mutations, 171 guarded frames and
  393 required frame failures. This is still a private research codec.
* [1532](results/1532.csv) replays the 52 hash-checked files of
  [1524](results/hold1524.csv), 61 frames, 108,897,941 bytes.
  Exact equality to 1521 on every packet, 28,630,161 bytes. With 659
  as a third control, 1,281 restores. Summed frame medians for 1521
  and 1528 are 227.880 and 225.039 ms encode, 93.148 and 92.736 ms
  decode. This panel was reused, so it adds regression coverage only.

Preserve 1528 for the lower memory cost and as a wire-equivalent
candidate. The full path shows mixed timings and still trails 1489.
Avoid promoting it or inferring a Silesia win. The next experiment
should isolate the resolved-distance pass and copy loop on identical
command triples. Measure their combined cost including bounds checks.

## Reproduction

Use the [same scratch layout and controls](weave-cmd.md). Keep the
matching br<ID>.cmd, compiler commands, binaries and raw results under
AST Bench/research1075/<ID>. Build the DLLs for 1526, 1527 and 1528
with the numbered br scripts, then build drivers with lab<ID>.cmd.
Pass Baseline as the first argument except for 1531 and 1532.

* 1526 and 1527 take duo1521.dll and the numbered metered DLL.
  1528 takes duo1489.dll and duo1528.dll. 1533 takes duo1528.dll.
  Run `py -B emit-check.py results/<ID>.csv` for these four.
* 1529 takes duo1489.dll, duo1521.dll, duo1528.dll. Save stdout
  as 1529.raw. For 1530 use the 1523 procedure with IDs 1489, 1521,
  1528. 1531 takes duo1528.dll. 1532 takes next659.dll, duo1521.dll,
  duo1528.dll and all paths in hold1524.csv in order, with a SHA-256
  check of every input before and after.
* Run `py -B weave-check.py results/<ID>.csv` for 1529–1532,
  appending the raw path for 1529. The script normalizes that file.
  All other drivers write CSV directly.
