# Gap transfers and concurrent restoration, 1986–2020

Windows Core i7-12700H. The previous [1981 engine](island-cluster.md)
is the control. Keep the same packet format. Measurements exclude disk
I/O and use externally delimited 4 MiB frames, including the checksum,
records and every byte required to decode within the supplied boundaries.
Do not extrapolate to the installed application, another processor or
Silesia. All changes remain in the independent research directory.

## Why more search speed failed to move parallel wall time

[Analysis of 1982](gap-trace.py) compares policies 0 and 18 with 20
workers on the hard set. Sum the wall intervals of the 124 sparse
frames in each run and divide by 20. Their median contribution is
22.57 and 22.67 ms. The remaining 22 frames contribute 17.21 and
16.74 ms. Last worker minus mean finish is 2.45 and 2.24 ms.
The shorter search on one core did not reduce the concurrent time in
sparse frames. This metric includes preemption. There are no hardware
bandwidth or cache miss measurements in this series.

[1986](results/1986.csv) parses the actual compact descriptors and
verifies literal gaps and matches against the input. For policy 18,
503,159,295 of the 517,725,312 sparse input bytes are copied verbatim.
With a 16 KiB minimum, 355,703,808 of those bytes are in complete
aligned checksum blocks. At 4 KiB and 2 KiB the amounts are 399,209,472
and 417,918,976. At 2 KiB, 2,617 of 273,568 records touch those blocks
and their initial source ranges total 3,712,644 bytes. This counts
whole initial ranges intersecting at least one such block, before
overlap expansion. It models an aligned destination. Actual stream
stores can shift by up to 63 bytes and omit a last partial block.
The first repeated zero marker offset totals 16,708,987 bytes across
the frames. Changing the speculative detector alone would affect
much less input than changing the gap transfer.

## Keep the packet, change the memory access

[GapCopy](gaps.hpp) already hashes whole 1 KiB blocks directly from
literal input and catches up from reconstructed output at boundaries.
Keep that rule. Stream full aligned output lines with AVX2, copy
prefixes and tails conventionally, and fence each streamed decode
gap before any reference or future digest can read output. The writer
only needs the existing final store fence. Unaligned source loads stay
within the gap. The non-AVX2 branch retains conventional copies.
Apply this only to the new layout 4 sparse packets with tag 244.
Other tags and the no-repeat shortcut keep their paths.

[1987](results/1987.csv) and [1988](results/1988.csv) use one DLL per
comparison, with the same four choices for policies 18 and 13. The
old encoder streams from 16 KiB and the decoder always uses cached
stores. The three alternatives use 8/32, 4/8 and 2/2 KiB encode/decode
thresholds. One warmup and eight balanced rotations on the 610 MB
hard set. Verify every byte of every encode against 1981 and every
restored byte against input after timing. Independent times are
medians. All changes below are median paired time differences, so
negative is faster. One worker is pinned to CPU 0. Multiple workers
use automatic OS placement with FIFO unless specified.

|Policy|Cutoffs KiB|Encode 1|Decode 1|Encode 20|Decode 20|
|---|---|---:|---:|---:|---:|
|18|8 / 32|−0.29%|−16.30%|+0.32%|−19.32%|
|18|4 / 8|+0.82%|−18.27%|−1.84%|−19.06%|
|18|2 / 2|+2.12%|−18.54%|−2.82%|−22.30%|
|13|8 / 32|−0.65%|−17.03%|−1.30%|−17.03%|
|13|4 / 8|−2.01%|−17.92%|−2.24%|−19.92%|
|13|2 / 2|−1.07%|−17.82%|−3.45%|−21.83%|

## Corrected fixed comparison on the i7-12700H

Freeze 2/2 KiB in 1989. Drop a redundant end-of-frame store fence for
decode only, which already fences after each streamed gap. Compare to
1981, one warmup and eight alternating pairs per worker count.

**Supersede the original 1989–1992 and 2009–2011 timings with 2012–2018.**
The old comparator kept a reference context alive only in the old DLL.
The flat detector selects its write policy from the number of live
contexts. The original single-worker comparison therefore used the
parallel detector for the old encoder only. The discrepancy was visible
on random (+33.55% time) even though the mixed path never ran. The
[balanced build of the driver](gap-batch.cpp) destroys the reference
context before either worker pool is launched. The random slowdown
disappears. The medium regression remains. Single-module comparisons
1987/88 and 1996/97 use the same detector for every arm. They identify
relative changes only. The context switch does not select the decoder
path, including the stored-frame tests below.

[Ten VSIX files](results/hold1991.csv) first seen in 1991 and 1992
were selected independently of performance before testing. Previous
exact hold hashes are excluded. Related files are possible. Check
source hashes before and after. Split each package independently and
exclude padding from codec calls and counts. Of 242,652,813 bytes and
62 frames, 222,672,795 bytes and 57 frames take the new path.
Outputs are 239,939,993 bytes for 18 and 239,451,565 for 13 in both
builds. The corrected comparisons reuse this panel.

|Run|Class|Policy|Encode 1|Restore 1|Encode 20|Restore 20|
|---|---|---:|---:|---:|---:|---:|
|2012|Random|18|−3.35%|−1.03%|−0.23%|−0.07%|
|2013|Hard|18|−0.40%|−18.34%|−2.84%|−23.22%|
|2014|Hard|13|+2.91%|−15.93%|−2.22%|−23.50%|
|2015|Medium|18|+2.96%|+1.56%|−0.31%|+0.56%|
|2016|Easy|18|+2.45%|+2.02%|+1.58%|−1.85%|
|2017|Packages|18|−3.91%|−27.20%|−2.75%|−26.19%|
|2018|Packages|13|−1.18%|−34.33%|−1.06%|−26.55%|

Hard and package restores win 8/8 for each policy and worker count.
Hard policy 18 medians in ms are 74.165 to 60.352 at one worker and
43.339 to 33.490 at twenty. On packages they are 27.357 to 19.529
and 17.057 to 12.463. Medium single encode loses 8/8 and worker cycles
rise 3.73%. There are no 244 frames in that class. Code generation and
placement could change under full LTO. The cause is not isolated.
Preserve the previous DLL and treat 1989 as a sparse restore candidate.

## Integrity and resource checks

[1993](results/1993.csv) compares entire packets from 1981 and 1989
and decodes in both directions for 584 frames per policy. The full
2.44 GB results remain 1,483,558,107 bytes (18) and 1,482,970,548
(13). The new reader rejects six mutations of every private sparse
packet, 1,488 total. [1994](results/1994.csv) repeats 1985's guarded
cases including 1,728 truncations. [1999](results/1999.csv) constructs
12,288 packets at both edges of protected pages, varying gap lengths
around powers of two, history distance, overlapping expansion and
all 64 tail offsets. In particular a match can immediately read from
a streamed gap. Both readers restore them and the new reader rejects
24,576 corrupted or truncated packets.

[1995](results/1995.csv) measures process peak working set including
harness buffers. 1981 to 1989 on hard with 18 goes from 600.738 to
600.730 MiB at one worker and 800.668 to 800.523 MiB at twenty.
For 13 the corresponding values are 600.742 to 600.734 and 800.430
to 800.457. One process per measurement. No evidence of meaningful
extra memory use.

## Reject batching empty ballots

[1996](results/1996.csv) and [1997](results/1997.csv) use a shared
DLL with the 1989 transfer and a lookahead that skips only completely
empty groups of 2, 4 or 8 ballots. On a hit, resume normal search so
a match crossing vector boundaries never changes future alignment.
Compare every packet with 1989. The extra ballot work when any signal
is present can offset loop savings. All three lose on single-worker
encode for both policies, by 2.42/3.22/4.95% with 18, and
2.18/4.94/8.89% with 13. None improves parallel encode wall time.

## Restore independently of the encoder

[1998](results/1998.csv) uses precompressed 1981 policy 18 packets on
hard. Compare two readers in alternating order, one warmup and six
pairs. Verify the whole output and recheck the compressed packets
after each pass. Times in ms. The new reader wins all 42 pairs.

|Workers|1981|1989|Paired change|
|---|---:|---:|---:|
|1|70.536|57.402|−18.60%|
|2|50.972|40.172|−21.78%|
|4|38.565|33.712|−10.98%|
|8|37.333|31.978|−15.48%|
|12|38.724|31.808|−18.07%|
|16|40.088|32.159|−20.06%|
|20|40.324|32.171|−20.49%|

## Width and two independent queue cursors

Use one 20-worker pool and the same 1989 decoder with stored 1981
packets. Measure the planner and barriers as part of the operation.
[The scheduler](gap-workers.hpp) examines frame headers only. Test
reduced concurrency when at least three quarters of original bytes
use direct or sparse tags 139/244 and at least two waves are available.
The arms are full FIFO, physical core count, half the available logical
processors rounded up, and a third rounded up (20/14/10/7 here).
Use a warmup and twelve rotations, four balanced orders repeated
three times. Recheck output and source packets for every batch.

[2000](results/2000.csv) and [2001](results/2001.csv) show 7 vs 20
workers changes hard time by −1.89% and package time by −1.48%, with
summed per-frame worker cycles falling 45.77% and 50.12%. These cycles
exclude barrier waiting, idle pool threads and planning. They do not
measure energy or total CPU utilization. On 128 full random frames
(2002), elapsed time rises 0.89% while cycles fall 45.04%. For
[2003](results/2003.csv) take 96 full random and 32 full medium
frames in order, one medium after every three random. For
[2004](results/2004.csv) group all medium frames at the end. These
are the same packets, with a different order. Seven workers lose all
12 comparisons in each case, adding 5.84% and 16.76% respectively.
Reject a universal cap even on the high-sparse layouts.

[2005–2008](gap-workers.py) replace the last two arms with independent
atomic cursors over two disjoint ranges made by partitioning the order
array. All 20 lanes can take ordinary work. Only seven may take sparse
work. One variant sends everyone to ordinary work first. The other
starts seven lanes on sparse work while the others take ordinary work.
When sparse work runs out the seven lanes can help finish ordinary
frames. No thread is pinned. Require every sparse frame in these two
arms to be processed by a permitted lane. Median paired changes vs FIFO.

|Run and layout|Cap 7|Ordinary first|Concurrent split|Split wins|Split worker cycles|
|---|---:|---:|---:|---:|---:|
|2005 interleaved|+3.57%|+4.54%|−3.10%|11/12|+4.24%|
|2006 grouped|+18.98%|+0.05%|−6.47%|11/12|+1.16%|
|2007 hard|−3.36%|−0.29%|+0.003%|6/12|−33.94%|
|2008 packages|−0.44%|+0.16%|+0.81%|5/12|−38.59%|

These schedules are experiments on one machine. Keep concurrent
partitioning for further mixed-data testing. Do not add these percentages
to the reader gains or assume seven is a good width on another CPU.

## 2019–2020, frozen desktop gate

[The ABI adapter](gap-lz.cpp) loads the archived duo1989.dll next to
fw.dll, sets Duo and kernel 4, literal policy 5 and cluster policy 18
on each worker call. Include its call overhead. The default research
adapter would otherwise keep Duo disabled. [2019](results/2019.csv)
checks both encoders byte for byte on all 584 frames. Disable the
research switches before each adapter encode to verify that it sets
them itself. Check every restore. A local smoke run with the fixed
lzbench executable produces 73,281,949 bytes for 02-medium/0000.bin
(200,000,000 bytes) at both worker counts.

On NL Desktop via the paired Transfer terminal, no remote display.
Intel Core Ultra 7 265K, 20 logical processors. Confirm original Silesia
211,947,520 bytes, benchmark executable and [frozen SHA-256 hashes](README.md#frozen-silesia-target)
on the desktop. The adapter SHA-256 is
F492D33628D6DB5E700EC61B4085377CE49FFDDD6FB66AFABDA5BD40F6FD2786
and the codec is
C71A5905941684BAA57150A1F47B1EA657E593DCDA70398EB3240552F2AE5AE4.
Three pre-run CPU load samples [0, 2 and 6 percent](results/2020/idle.txt).
One run per worker count. Both exits 0, both stderr files empty.
Read the original CSVs back over the terminal and verify remote hashes.
The executable still prints its fixed FW3 AST 948 label. See the
[corrected ledger](results/silesia.csv). Only the FW3 entry was run.

    start /b /wait /affinity 1 lzbench.exe -x -t0,0 -i1,1 -I1 -o4 -qq -efw3 -T1 -b4096 "..\AST948Bench1231\silesia.tar" >one.csv 2>one.err
    start /b /wait /affinity FFFFF lzbench.exe -x -t0,0 -i1,1 -I1 -o4 -qq -efw3 -T20 -b4096 "..\AST948Bench1231\silesia.tar" >multi.csv 2>multi.err

|Workers|Bytes|Encode MB/s|Restore MB/s|Required encode gain|Required restore gain|
|---|---:|---:|---:|---:|---:|
|[1](results/2020/one.csv)|67,183,701|609.88|2,012.29|17.79%|12.67%|
|[20](results/2020/multi.csv)|67,183,701|7,457.37|20,808.95|29.01%|19.47%|

No gate passed. Beat 65,436,305 strictly by saving at least another
1,747,397 bytes. Against 1177's hybrid 548 the new output saves
1,232,018 bytes, closing 41.35% of the prior gap. The observed changes
in throughput are −6.73%/−5.73% at one worker and +10.98%/−8.07% at
twenty. These are single runs at different times. The lzbench pool
does not use the experimental FW3 scheduler. Do not tune on Silesia.
Next isolate general path performance with separate code generation
for the sparse kernel and verify cost on untouched mixed data before
considering another gate run.

## Reproduction

Shared snapshot under Documents/FW3 Data/FW3 Compress/AST Bench/
research1075/gap1986. Keep the binary identities, test manifests
and original ledgers intact. Run [gap-check.ps1](gap-check.ps1)
to recheck hashes, per-frame sizes, identities, iteration orders and
timing statistics without retiming. Driver output must be saved to
separate scratch paths. Rebuilds use the lab environment and archived
cmd files. In the following, DLL IDs abbreviate duo<ID>.dll.

* rank1986 takes Baseline and 1981. rank1993 and rank1999 use 1981
  then 1989, with Baseline as the first argument for 1993 only.
  rank1994 takes 1989. mem1984 takes Baseline, 1989, policy label
  198113 or 198118 and worker count, one then twenty. rank2019 uses
  Baseline, 1989 and fw.dll in the same folder as the DLL.
* Batch drivers take Baseline, old DLL, new DLL, policy 18 or 13 and
  optional arguments below. batch1987 uses 1981 and 1987. batch1996
  uses 1989 and 1996. Both test 18 then 13. All other batch drivers
  compare 1981 and 1989. batch1989 covers 1989/90. batch1991 covers
  1991/92 with hold1991 paths in order. batch1998 uses 18.
* 2000, 2001, 2007 and 2008 use matching drivers with 18. Append
  hold1991 paths for 2001 and 2008. batch2002 takes 18 then layout
  0/1/2 for 2002–04, batch2005 takes 18 then 1/2 for 2005–06.
* Use batch2012 with the class directory name after the policy for
  2012–16 in table order. Use batch2017 with the manifest paths for
  2017/18. The superseded 2009–11 comparison used batch2009 with
  18 and 01-easy, 02-medium or 04-random.
* To convert raw stdout in a separate copy use gap-workers.py for
  2000–08 and gap-batch.py for other batches, passing ID and raw path.
  Python scripts expect the project results layout, including earlier
  hold files and reference ledgers. Preserve the original CSVs.
