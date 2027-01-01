# From Slot to private commands without SeqDef

1643–1664. Local i7-12700H, Windows x64, four RAM sets of
610,000,000 bytes. Fixed 4 MiB frame limits, original lengths provided
by the driver. Sizes cover the maps, digest, internal headers,
dictionaries and payload. No changes to shipping code, disk scheduler,
preprocessing, the desktop or Silesia. Keep the 1635 binary frozen.

## Where does the data go?

[1643](results/1643.csv) compares the original 1635 DLL and a copy
with counters at the end of the private Slot search, writer entry
and final block decision. All 584 packets match exactly and the two
DLLs cross-restore each other's packets. Reconcile each retained
command count with [1635](results/1635.csv). Hard and random do not
enter this branch. The early-rejection opportunity is tiny.

|Class|Calls|Commands issued|Kept|In RLE blocks|In raw blocks|Long-length blocks|
|---|---:|---:|---:|---:|---:|---:|
|Easy|5,205|15,618,623|15,618,575|10|38|285|
|Medium|6,287|32,442,839|32,442,677|2|160|35|

Only 210 of 48,061,462 commands are discarded. The existing direct
distance optimization already avoids reconstructing repeat codes.
It still writes eight-byte SeqDef records, reads them for rank and
frequency assignment, and reads the length fields again while
writing bits in reverse. No rejection rule was added.

## Two representations

[1644](results/1644.csv) stores a private eight-byte record containing
the actual distance and the two low length words. The high bits of
the distance word carry the 17th bit of each length. The subsequent
forward pass still computes the ranks and counts. This isolates the
format and the change of storage location.

[1645](results/1645.csv) moves rank selection, symbol assignment and
histogram updates into the search. Store a single eight-byte token
with three symbol IDs, total bypass width and 32 low residual bits.
A reverse pass uses the known final models to write ANS bits. The
extra high words are also consumed in reverse. A rank needs at most
22 residual bits within the 4 MiB prefix. If the total exceeds 32,
the two lengths require at least 11 bits together, so at least one
uses six bits and consumes at least 64 bytes. This bounds the side
array at 2,048 entries per 128 KiB block. The command count is bounded
by the minimum match length of three.

Both representations use the existing per-worker command scratch
while the literal stage is inactive. The setup hook clears the binding
before every private block. Only an eligible parser with an initially
empty store can bind it. The writer checks the store identity and
consumes the binding once. The stock literal compressor still needs
the true number of sequences for its compressibility heuristic.
Supply that count without advancing the SeqDef pointer. A tight
output limit can require a temporary allocation of up to 12 times
the command count plus 2,048 bytes per worker. The fallback checks
the final size before copying. The standard paths retain the original
store. This experimental hook assumes one synchronous contiguous
frame, a private command reader and no external sequence collector.

## Detecting partial coverage

[1654](results/1654.csv) initially failed the zero-stock-record check.
The 290 search has two policies. Policy 573 and its 650 specialization
entered the private path. Printable input through policy 420 also
uses 290. The original filter had missed that route. Verify the
partial result explicitly against all of 1643. On easy, 12,381,388
of the 15,618,623 commands still used SeqDef. On medium all
32,442,839 took the private path. The old CSV column "wide" indicates
search mode 290, independently of literal coding. Retain these as
partial results only.

[1646](results/1646.csv) compares 1635, 1644 and 1645. On medium the
1635/1644/1645 median encode times were 1483.737/1533.632/1482.241 ms
single and 184.382/181.422/181.843 ms parallel. Fusing the forward
pass did not provide a clear win over 1635. Easy paired encode time
grew by 0.46% and 2.65% with 1645. [1647](results/1647.csv) records
peak working sets. [1649](results/1649.csv), [1650](results/1650.csv)
and [1651](results/1651.csv) give 1635 vs 1645 encode totals of
208.222 vs 206.142 ms on mixed, 37.860 vs 38.108 on 18 fresh binary
files and 34.857 vs 35.519 on text.

[1655](results/1655.csv) enables the fused writer on the missing
route. [1656](results/1656.csv) additionally lets the parser gather
literal bytes directly into the output with a three-byte header
reservation. Require room for the source length plus the header and
overcopy allowance. Restore the original literal pointers immediately
after the parser returns, including error paths. For a final literal
section below 2,048 bytes, copy it to the stock buffer before the
standard compressor can overwrite it. The wide path detects an exact
destination match and skips the copy. The compaction pass is unchanged.

[1657](results/1657.csv) compares the instrumented build of 1656 with
1635 and reconciles every search, command and block outcome with
1643. All 48,061,462 private commands went through the FW3 writer,
zero SeqDef records on those paths. The normal development buffers
allowed all 8,743 large sections to skip the second copy. This is
199,105,420 logical bytes, excluding 2,154,149 bytes in small
sections. It does not measure DRAM traffic. Zstd still provides
the surrounding block machine, literal fallback, length classes,
context and allocation. The standard sequence workspace is still
reserved.

|Class|Large sections|Direct bytes|Small sections|Small bytes|
|---|---:|---:|---:|---:|
|Easy|2,676|14,197,440|2,529|1,947,177|
|Medium|6,067|184,907,980|220|206,972|

## Full coverage

[1658](results/1658.csv). Same CPU, indexed 610 MB classes.
One warmup, three single and six parallel rounds per method in a
rotating order. Times are wall medians in ms. Changes are medians
of per-round time ratios vs 1635. The two statistics can disagree
near zero. Each of 1646 and 1658 verifies 9,636 warmup and timed
restores, equal packets across all three methods and cross-reads
between the two candidates. Neither candidate changes the decoder
algorithm. Timing can still move with code layout and CPU load.

|Input|Workers|Operation|1635|1655|1656|1655 change|1656 change|
|---|---:|---|---:|---:|---:|---:|---:|
|Easy|1|Encode|600.538|582.320|575.585|−3.11%|−4.16%|
|Easy|1|Decode|214.035|222.579|217.750|+3.99%|+1.30%|
|Easy|20|Encode|66.380|64.851|66.094|−2.44%|+0.09%|
|Easy|20|Decode|36.985|36.594|36.788|−1.93%|−0.85%|
|Medium|1|Encode|1533.042|1500.162|1511.715|−1.21%|−1.39%|
|Medium|1|Decode|545.072|562.021|561.204|+4.09%|+2.96%|
|Medium|20|Encode|186.702|184.143|182.893|−1.12%|−2.37%|
|Medium|20|Decode|67.495|68.205|68.578|+2.04%|+0.48%|

1655 wins 16 of 18 paired encodes and 8 of 18 paired decodes.
1656 wins 12 of 18 paired encodes and 7 of 18 paired decodes.
Relative to 1655, direct literal placement saves 1.08% on easy
single and 0.77% on medium parallel while costing 1.09% on easy
parallel and 0.66% on medium single. Moving logical bytes does
not guarantee a time win. [1659](results/1659.csv) measured medium
process peak working sets of 604.410/604.297/604.176 MiB single,
885.598/884.016/882.133 MiB parallel. Peak commit at 20 workers
was 888.758/888.910/889.867 MiB. One observation per process.

## Checks

All four uninstrumented candidates match the standalone reconstruction
from 1489 and the 1635 ledger on all 584 frames. Total
1,486,663,783 bytes. All restored bytes match. [1648](results/1648.csv)
and [1660](results/1660.csv) check 768 sections, 3,834 invalid cases,
6,128 flips and 171 guarded frames each. Each rejects 393 damaged
private frames. [1652](results/1652.csv) and [1653](results/1653.csv)
exercise each representation independently with 1,223,285 commands,
including long lengths and 512 consecutive wide residuals. Per
representation 6,278 cases at three output bounds. Full reservation
and exact size return the independent writer's bytes. One byte short
fails. Each buffer ends at an inaccessible page.

[1664](results/1664.csv) covers six input shapes at 17 lengths with
seven output bounds, including limits around the in-place decision.
All 714 results match 1635. 453 return private frames and 71 return
no result with constrained space. Every successful frame is read
by the reference and both candidates. Inputs, output limits and
decode destinations end at guard pages.

## File panels

Single-worker sums of per-frame medians after one warmup and six
observations. All three packet streams agree. The fresh panel has
12 Windows DLLs and 12 system drivers selected before timing. File
hashes differ from earlier panels, though software may be related.

|Files|Input|Packed|1635 enc/dec ms|1655 enc/dec ms|1656 enc/dec ms|
|---|---:|---:|---:|---:|---:|
|[52 mixed](results/1661.csv)|108,897,941|28,630,161|210.421 / 71.160|206.473 / 72.030|204.140 / 71.965|
|[24 fresh](results/1662.csv)|20,169,240|7,985,272|49.698 / 17.833|49.524 / 18.019|49.218 / 17.995|
|[50 text](results/1663.csv)|29,213,591|3,210,084|35.155 / 11.265|34.346 / 11.450|34.236 / 11.366|

## Decision

Preserve 1655 as the direct writer candidate and 1656 for literal
placement experiments. Keep 1635 as the unmodified comparison point.
Both candidates reduce encode time on all three file panels, but
all three panels decode a little more slowly. No production switch.
A useful next control is to keep the exact 1635 decoder machine
code when measuring the new encoder, then isolate the effects of
the interleaved working sets and compiler layout. A separate size
study should use the native token stream to measure which residuals
still have predictable structure. No new Silesia claim.

## Reproduction

Use [the existing setup](cursor.md). The numbered archives in
AST Bench/research1075 include br<ID>.cmd, lab<ID>.cmd and snapshots.
The earlier 1644 and 1645 builds omit LINK_ALL. The integrated
candidates use LINK_SLOT=2 and LINK_ALL. Only 1656 and the 1657
audit additionally use LINK_LITERALS. SHA-256 values follow.

* 1635 6424B85798787D36332C75AE141E476DA2886CECE659D86E3A42B73B12DB9EAE
* 1644 5917FBB578E34D5796521C0EA52BC66BABE331A8BC64C297698AD411046F25C1
* 1645 1EB06A758ACCF951A478D5CAD5D720DAAC01618969EF1C8AD630BCA7526AB815
* 1655 ED599DCD6FC5C26CEEEA64895F933005B6D92019B4D3FD2AA01B7EF035B04ED1
* 1656 17581306A89C09A166F6832094EA13A697F4974B86CA1A567E5D1F46FB8BEC25

Save stdout as results/<ID>.csv except for the two raw batches.

* rank1643, rank1654 and rank1657 use Baseline, duo1635.dll and
  their numbered audit DLL. rank1644, rank1645, rank1655 and
  rank1656 use Baseline, duo1489.dll and the candidate DLL.
  rank1652 and rank1653 use no arguments. rank1664 takes DLLs
  1635, 1655 and 1656. Use `py -B link-check.py results/<ID>.csv`.
* 1646–1651 and 1658–1663 follow the batch, memory, guarded-frame
  and panel procedures in [cursor.md](cursor.md). Use the same
  triples for batches, memory and panels, respectively 1635, 1644,
  1645 and 1635, 1655, 1656. Guard the last DLL of each triple.
  Check input hashes before and after the panels. Use manifests
  1524, 1650, 1607 then 1524, 1662, 1607. Run
  `py -B weave-check.py results/<ID>.csv` with the path to
  <ID>.raw appended for the batch runs.
