# Worker cost and match sampling

## 1178 and 1179 on the 265K

The Silesia gates and frozen measurements are unchanged. Diagnose 548
using only the development sets. Run pool-trace.exe W Baseline DLL with
the 1178 next548.dll, then with the 1179 phase build of 548. Pin the
process to CPU 0, all eight P cores, all twelve E cores and all twenty
cores in turn. The P set here is 0,1,6,7,8,9,18,19. Use pool-trace.py
on each results directory. CSV files include the actual processor
numbers and efficiency classes. Each binary verified 3,968 frame round
trips across 48 batches, including the first passes. Both runs gave
identical per-frame sizes. The full medium set packed to 237,087,576 B.

The driver links the pinned lzbench queue. Each phase times submission
through completion of a FIFO batch. Exclude pool and context creation,
file I/O, output poisoning and comparison. Include worker timing probes.
Even W=1 uses the queue here. These diagnostics do not replace official
lzbench results. Each cell is the median of three warm runs in ms.

| Development layout | CPU 0 | 8 P | 12 E | 20 | 20 speedup |
|---|---:|---:|---:|---:|---:|
| 51 mixed frames, encode |182.883|28.473|29.960|19.451|9.40x|
| 51 mixed frames, decode |70.509|11.712|12.707|9.856|7.15x|
| 51 medium frames, encode |344.451|50.534|51.625|32.180|10.70x|
| 51 medium frames, decode |127.361|19.125|18.826|11.983|10.63x|
| 146 medium frames, encode |989.763|136.593|136.319|75.911|13.04x|
| 146 medium frames, decode |380.820|52.480|52.088|32.369|11.76x|

For mixed input, 73.0% of the available worker time falls inside encode
calls. The last finish trails the mean finish by 4.968 ms. For full
medium the corresponding numbers are 93.4% and 4.727 ms. Full medium
has 5.042 ms outside calls per worker, compared with 21.394 ms extra
inside calls over the CPU 0 workload divided by 20. Even ideal queue
balancing alone cannot close that gap. Per-frame timers include waits
and preemption. They do not measure CPU utilization or memory stalls.
Matched filtered frames on 20 workers cost 1.136x on P and 1.590x on E
vs CPU 0. Require the same starting and finishing processor number for
that comparison. This does not rule out migration inside the call.

1179 instruments the scratch Zstd sources. Use the uninstrumented 1178
for wall time. Warm per-frame means in ms on the full medium input follow.
Selection precedes the filtered copy, which includes the hash. Literal
and command timers nest within entropy. Do not add them a second time.

| Workers | Path | Total | SeqStore | Entropy | Hash or filtered copy |
|---|---|---:|---:|---:|---:|
|1|52 regular|6.9483|4.9920|1.7687|0.1179|
|1|94 filtered|6.6390|4.2794|1.6112|0.6796|
|20|52 regular|10.2524|7.5804|2.1410|0.3718|
|20|94 filtered|9.4150|6.2415|1.8907|1.1300|

The 20-worker sequence builder consumes 74% and 66% respectively.
Inverse transform with checksum costs 1.0825 of 4.3132 ms on filtered
frames. Prioritize match sampling and sequence construction. Revisit
the short-batch tail separately. The mixed batch interleaves 17 frames
from each of easy, medium and hard. The short batch uses the first
51 frames of medium. Both are development diagnostics, not holdouts.

## 1180 | Spacing on normalized input

Run frontier.exe Baseline --probe-spacing with affinity 1, then
matches.py results/1180.csv. Keep 548 selection, XXH3, outer frame and
decoder. Only vary the forward walk inside the matcher on normalized
data. All 2,160 round trips passed. Easy and hard produced identical
sizes for every mode. The table sums per-frame medians on the medium
screen (16 x 4 MiB, three rotations). Gap is the second key's offset
from the first, rep is the repeat offset. With gap two, backfill the
missing byte at +1 instead of duplicating the insertion at +2.
Default skip growth adds one per 128 literals.

| Mode | Gap / rep | Base step | Bytes | Encode ms | Decode ms |
|---|---|---|---:|---:|---:|
|548|1 / 2|3|26,444,458|105.693|38.364|
|552|2 / 1|3|26,568,005|107.764|38.404|
|553|2 / 2|3|26,501,690|105.553|38.536|
|554|2 / 3|3|26,558,810|106.145|38.289|
|555|1 / 2|4|26,770,252|104.037|38.486|
|556|2 / 3|4|26,923,774|104.098|38.346|
|557|3 / 2|4|26,944,757|103.516|38.054|
|558|3 / 1|4|27,021,353|104.422|38.158|
|559|1 / 2|3, grow every 16|26,974,849|102.617|38.083|
|560|1 / 2|3, grow every 32|26,596,850|103.997|38.361|
|561|1 / 2|3 then 4 after 3|26,696,940|104.716|38.334|
|562|1 / 2|3 then 4 after 9|26,587,005|105.121|38.484|
|563|1 / 2|2 then 4 after 2|26,633,149|106.051|38.179|
|564|1 / 2|2 then 4 after 6|26,504,089|106.666|38.150|
|565|2 / 2|3 then 4 after 3|26,740,073|104.347|38.517|

Every candidate lost bytes. Fastest 559 saves 2.91% time at a 2.01%
size cost, with variation even in the unchanged paths. Reject this
family for the combined objective. Keep 548's walk and instead try
moving independent work ahead of the backwards extension on each hit.
Unlike 215's eight-literal minimum, the new word probes can read into
the preceding sequence and clamp consumption at the literal anchor.

## 1181 | Make the two boundaries independent

Run frontier.exe Baseline --extent with the same screen and affinity.
Each new mode uses exactly the matched bytes that the tag hit verified
(6 on regular, 7 on normalized). Keep text and sparse routes intact.
Even modes extend left first, odd modes count to the right first then
add the recovered bytes. Test 568/569 and 574/575 with a little-endian
reverse XOR word, clamped to the prefix and the current literal run.
574/575 skip the word on empty literal runs. 570/571 tentatively take
one byte before the scalar loop. 572/573 instead count the right edge
first for the recent-distance hit, where one preceding byte may match.
No table changes, format fields or new decoder decisions.

| Pair | Medium encode ms, even / odd | Faster blocks out of 16 |
|---|---:|---:|
|548 reference|105.690|–|
|566 / 567|105.371 / 104.740|9 / 13|
|568 / 569|108.931 / 104.598|3 / 10|
|570 / 571|108.231 / 105.171|1 / 11|
|572 / 573|102.568 / 103.071|16 / 16|
|574 / 575|106.703 / 103.624|6 / 11|

1,584 round trips. Every compressed frame matched 548 byte for byte.
The word load by itself was slower. Advance 572 and 573 alongside 567
to distinguish the repeat change from the order of direct-hit counts.
No decoder speedup expected. The decoder receives identical streams.

## 1182 | Full desktop validation

Use the -Segments driver with --extent-full W and --peak W MODE on the
265K. Affinity 1 and FFFFF respectively. Each of four sets is 610 MB.
One warmup and four rotating rounds. Check every packed frame against
548 outside timing, every restored byte against the source. full.py
also checks sizes vs 1174, counts and the exact trial order. All modes
give 51,560,881 / 237,087,576 / 594,851,986 / 610,001,898 bytes for
easy, medium, hard and random. 23,360 frame round trips plus 1,168
in separate peak runs. The aggregate sums the per-set medians.

| W | Mode | Medium encode / decode ms | All encode / decode ms | Peak working set / commit MiB |
|---|---|---:|---:|---:|
|1|548|983.672 / 374.824|1555.704 / 609.790|1832.633 / 1832.895|
|1|567|972.588 / 373.621|1542.210 / 608.123|1832.633 / 1832.902|
|1|572|957.924 / 373.108|1529.200 / 608.422|1832.625 / 1832.895|
|1|573|962.814 / 375.033|1533.157 / 610.711|1832.625 / 1832.891|
|20|548|74.788 / 31.279|145.468 / 91.764|1939.414 / 1982.430|
|20|567|73.488 / 31.983|144.962 / 92.557|1938.938 / 1982.230|
|20|572|73.559 / 30.869|144.876 / 91.608|1939.234 / 1982.508|
|20|573|73.027 / 31.772|143.915 / 92.219|1939.312 / 1982.738|

Process peaks include all harness buffers on medium. 572 is fastest on
one worker. 573 wins all four medium encode rounds at both worker counts.
The unchanged decoder was slightly slower for 573 in this run. Do not
infer a decoder improvement. 548 and 573 have the same output, same
decoder algorithm and same scratch requirements.

## 1183 | Local independent DLL inputs

Use the 1182 executable on CPU 0 with --extent-check followed by these
System32 files in order. See results/1183.csv for input XXH3 and bytes,
target-check.py for checks. One warmup then eight rotating trials. All
828 frames passed both comparisons. This is a separate machine, so use
within-run comparisons only.

| File | Frames filtered / total | 548 ms | 567 ms | 572 ms | 573 ms |
|---|---:|---:|---:|---:|---:|
|nvcuvid.dll|0 / 8|48.966|48.763|48.309|48.155|
|edgehtml.dll|4 / 7|61.240|60.068|60.660|59.982|
|Windows.UI.Xaml.dll|3 / 5|40.325|39.655|39.138|39.525|
|onnxruntime.dll|2 / 3|21.283|21.085|20.813|20.823|

Sum of median encode times for 573 fell from 171.814 to 168.485 ms,
1.94% less. 29 of 32 paired file/trial observations improved. Select
573 for a standalone DLL comparison. Preserve both 548 and 572.

## 1184 | Check the compiled adapters in the actual worker queue

Use the unchanged 1177 DLL and a new -Segments -StreamGate -ShortParser
573 DLL (SHA-256 9e8886dd84bab604dc654547cc40e9df30871a83fbbef2f992f87eb0b98b63c1).
stream-check.exe --cutoff next548.dll next573.dll matched 44 frames,
passed 88 cross-decodes and rejected 44 altered digests locally.
On the 265K run pool-trace.exe W Baseline next548.dll next573.dll with
W=1 and 20. The driver now requires every method to match the first
method's exact packed bytes. Analyze using pool-trace.py results/1184 2.
All 6,944 frame round trips passed. Timings are warm medians of six
alternating pairs per row in ms. Exclude the first pass per method.

| W | Layout | 548 encode | 573 encode | 573 wins | 548 decode | 573 decode |
|---|---|---:|---:|---:|---:|---:|
|1|mixed|181.952|180.021|6/6|69.952|70.153|
|1|short|344.635|337.059|6/6|127.136|126.313|
|1|medium|985.800|974.067|6/6|380.289|379.288|
|20|mixed|19.923|19.398|5/6|9.669|9.755|
|20|short|30.562|30.493|4/6|11.854|11.690|
|20|medium|75.371|75.603|3/6|33.101|32.633|

573 won all 18 single-worker pairs. The 20-worker medium gain from
1182 did not hold. Total reported worker cycles fell from 5,308 to
5,234 million while the median wall time rose by 0.31%. Treat this
as inconclusive. The mixed improvement is encouraging but partly
coincides with a smaller tail. Keep 573 as a single-worker research
candidate and retain 548 for comparisons. No production change or
new Silesia run. This family preserves every compressed byte by
design, leaving the 2,979,415-byte Silesia shortfall untouched.

Next separate changes in match coverage from changes in token cost.
Instrument the frozen walk to count 6-byte hits whose seventh byte
differs, the associated literal and offset costs, and long matches
they displace. Test whether cheaply detectable prefix patterns can
predict when a short match is useful. The fixed key widths and
unconditional stride changes already have controls. Do not select
a policy on the final corpus.
