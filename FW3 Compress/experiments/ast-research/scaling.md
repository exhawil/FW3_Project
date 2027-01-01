# 1138 onward | Parallel efficiency on independent development data

The frozen lzbench multithreaded encoder queues consecutive chunks in
input order. See bench/lzbench.cpp, lzbench_compress_mt and
lzbench_decompress_mt and bench/threadpool.cpp, ThreadPool::workerThread.
Each pool thread has a work context. Output uses separate slots. The
compression step sums lengths without moving data to close the gaps.
A change in the FW3 work queue cannot change that external order.

## 1138 | Worker traces

Use the 285 DLL archived in 1136 on NL Desktop. Build waves.cpp with
MSVC x64 /std:c++20 /O2 /MD /EHsc /DNOMINMAX and the original codecs.h.
Run waves.exe next285.dll <Baseline> W, directing stdout to
results/1138/wW.csv. W in 1,4,8,12,16,20. Use process affinity masks
1,F,FF,FFF,FFFF,FFFFF respectively, with no thread pinning. Run
py -B waves.py results/1138. This measures the independent research
queue, including planning and two barriers. The timer does not cover
file I/O, starting the threads, creating work contexts, poisoning the
output or verification. Each set starts with a fresh pool and a first
untimed-for-ranking FIFO pass, then three timed rotations. The first
pass is separately recorded. At 20 workers compare a shared FIFO cursor
(0), fixed cyclic assignment (1) and decreasing estimated cost with a
shared cursor (2). Encoding prioritizes general, text then sparse.
Decoding uses the profile byte and compressed length.

* Short input is the first 51 contiguous 4 MiB frames of medium.
* Mixed input alternates easy, medium and hard, 17 full frames each.
  Take round-robin files 0–3 with starts on quarters of the valid range.
* Medium is the full 610 MB set, 146 frames. Each W reproduces the
  245,824,775 bytes from 1135. All 90 round trips passed. Each later
  pass also matched the first packed frames exactly within its pool.

Median time in ms for dynamic FIFO. Worker counts increase from left
to right. Worker counts also change the available mix of processors.
These results do not isolate memory bandwidth or a specific CPU cache.

| Input and operation | 1 | 4 | 8 | 12 | 16 | 20 |
|---|---:|---:|---:|---:|---:|---:|
| Short encode | 353.859 | 104.192 | 59.378 | 40.934 | 33.528 | 30.608 |
| Mixed encode | 189.722 | 59.212 | 34.741 | 25.482 | 23.220 | 19.826 |
| Medium encode | 1062.141 | 304.627 | 167.141 | 113.569 | 91.714 | 75.552 |
| Short decode | 121.994 | 35.798 | 21.131 | 14.226 | 11.681 | 10.935 |
| Mixed decode | 67.784 | 21.532 | 13.354 | 10.548 | 9.638 | 9.299 |
| Medium decode | 364.788 | 104.914 | 56.464 | 37.873 | 32.436 | 28.206 |

Tail is latest worker completion minus mean worker completion. Busy
share is summed per-frame wall time divided by W times batch wall
time. It includes preemptions and is not processor utilization.

| 20 workers, encode | FIFO ms | FIFO busy share | Tail ms | Cyclic ms | Weighted ms | Weighted tail ms |
|---|---:|---:|---:|---:|---:|---:|
| Short | 30.608 | 78.1% | 6.420 | 33.949 | 31.289 | 6.903 |
| Mixed | 19.826 | 67.9% | 5.948 | 20.328 | 16.508 | 2.087 |
| Medium | 75.552 | 92.9% | 4.914 | 89.526 | 77.169 | 5.190 |

Fixed assignment lost on all three encode batches. Short FIFO took
33.296 ms on first use vs 30.608 ms warm. First-use includes demand
paging and other effects so the difference cannot be assigned solely
to workspace allocation. Medium sustained 14.06x single-worker encode
throughput with 20 workers, mixed 9.57x. The 51-block mixed shape is
a development example, not a measurement of the Silesia distribution.

## 1139 | Can we shrink the last wave?

Build batches.cpp with the same switches as waves.cpp. Use affinity
FFFFF, batches.exe next285.dll <Baseline> 20, py -B batches.py results/1139.
One warmup and six rotations per policy per set. Medians include planning.
The first eight or fewer evenly spaced probes use the same classifier as
the encoder. Stop on the first disagreement. Only a disagreement triggers
full classification and sorting by estimated cost per frame, with weights
8, 4 and 1 for general, text and sparse times raw length. The decoder
orders by packed length capped at half the raw size, except for sparse
frames which cost 1/16 raw size. Ties keep input order.

Policy 0 is FIFO. 1 keeps the boundaries with the adaptive order. 2 and
3 split the last ten frames into halves or quarters, 4 halves all frames.
5 halves the last ten only when probes agree. All except 0 use adaptive
ordering. Sizes include the frame tags and digests. As in lzbench the
caller supplies frame boundaries. An archive would also have to pay for
the extra index entries when splitting.

| Input | Policy | Extra bytes | Encode ms | Decode ms |
|---|---:|---:|---:|---:|
| Short | 0 | 0 | 30.607 | 10.820 |
| Short | 1 | 0 | 30.990 | 10.654 |
| Short | 3 | 4,443,543 | 26.561 | 9.252 |
| Mixed | 0 | 0 | 19.650 | 9.375 |
| Mixed | 1 | 0 | 16.779 | 8.167 |
| Mixed | 3 | 471,900 | 15.327 | 8.146 |
| Mixed | 4 | 1,737,492 | 15.229 | 8.091 |
| Medium | 0 | 0 | 75.004 | 27.965 |
| Medium | 1 | 0 | 75.912 | 27.029 |
| Medium | 3 | 460,252 | 71.875 | 25.742 |
| Medium | 4 | 12,236,278 | 72.788 | 25.861 |

126 round trips passed. All 49 runs with unchanged frame boundaries
matched the reference packed bytes. Mixed encode tail fell from 5.982
to 2.340 ms with 1, including 0.162 ms to plan. Extra history resets
with 3 cost 5.54% on short. Retain fixed boundaries for the next test.

## 1140 | Full sets and scratch memory

Use build-frontier.ps1 and run frontier.exe <Baseline> --planned W
with W=1,20 and masks 1,FFFFF. Run --peak W M in separate processes
for each mode M on medium. Check with py -B full.py results/1140.
315 applies 1 from 1139 only with multiple workers. 316 reduces Zstd's
otherwise unused native hash table from log 17 to ZSTD_HASHLOG_MIN
when using the private index for inputs at least 128 KiB. Both 285 and
its text parser 262 use that index. The actual lookup table stays intact.
317 enables both changes. Build the standalone 316 DLL with -StreamGate
-ShortParser 316. Prior 285 DLL and previous production build preserved.

Four 610,000,000-byte sets of 1,000 files each, 146 frames per set.
One warmup and four rotations, sums of per-set medians in ms. Compare
peak process working set and commit in MiB including test buffers.

| Mode | 1 encode | 1 decode | 20 encode | 20 decode | 20 peak WS | 20 peak commit |
|---:|---:|---:|---:|---:|---:|---:|
| 285 | 1618.703 | 601.040 | 147.197 | 88.958 | 1949.430 | 1992.168 |
| 315 | 1624.705 | 600.443 | 149.339 | 87.260 | 1949.348 | 1992.273 |
| 316 | 1622.572 | 601.376 | 147.007 | 88.346 | 1939.172 | 1982.238 |
| 317 | 1622.871 | 601.271 | 147.947 | 87.197 | 1938.848 | 1982.266 |

All 160 set trials and eight peak runs restored every byte. The four
sets produced 1,502,705,036 bytes combined for each mode. All 23,360
timed and warmup frames were checked against the 285 reference, including
the reference pass. 316 saves about 10 MiB at 20 workers with inconclusive
speed differences. 317's 1.98% lower parallel decode time came with 0.51%
higher encode time. Homogeneous queues do not provide a general speed win.

## 1141 | Test the actual lzbench pool in isolation

Compile pool-test.cpp with the same switches as 1138, adding
/DBENCH_REMOVE_AOCL /I. /I"<lzbench>/bench" and the pinned checkout's
unmodified bench/threadpool.cpp. Use the adapter codecs.h in the scratch
directory. Threadpool source SHA-256
c38b6aa517fbef9ef03d733c9dbcc0b205f6228b9caf7ed716f998919d50ee73.
316 DLL SHA-256
90de529f039a0d02329ce7faa4e44b9f4b7a0ed1204befe9db99812ecb547999.
Use affinity FFFFF and pool-test.exe next285.dll next316.dll <Baseline>.
Check times.csv with py -B pool-test.py results/1141.

Rotate the four combinations for eight rounds per layout. Each combination
starts a fresh pool in the same process, followed by one reuse. Measure
planning through completion on existing buffers, excluding pool and
context construction, output poisoning, comparison and file I/O.
First includes worker first use, not whole-process startup. The second
mixed layout cycles hard, random, easy and medium. It takes starts of
files 4–10 and ends of files 4–9 to fill 51 slots. The layout is new,
but its data already appeared in 1140. All 192 round trips matched.
Every 51-frame result matched the initial 285 FIFO packed bytes for its
layout. Lengths were 80,274,617, 102,683,502 and 134,610,995 bytes.

| Layout | Mode | Order | First encode ms | Reuse encode ms | First decode ms | Reuse decode ms |
|---|---:|---|---:|---:|---:|---:|
| Short | 285 | FIFO | 32.474 | 30.551 | 10.784 | 10.696 |
| Short | 285 | Weighted | 32.469 | 30.711 | 10.563 | 10.505 |
| Short | 316 | FIFO | 31.605 | 31.160 | 10.755 | 10.682 |
| Short | 316 | Weighted | 31.926 | 31.018 | 10.665 | 10.541 |
| Mixed | 285 | FIFO | 20.402 | 18.733 | 9.147 | 9.207 |
| Mixed | 285 | Weighted | 17.888 | 17.266 | 8.216 | 8.176 |
| Mixed | 316 | FIFO | 20.455 | 19.772 | 9.401 | 9.236 |
| Mixed | 316 | Weighted | 18.070 | 17.533 | 8.115 | 8.189 |
| Alternate | 285 | FIFO | 17.393 | 16.314 | 8.350 | 8.541 |
| Alternate | 285 | Weighted | 15.217 | 14.520 | 8.032 | 7.866 |
| Alternate | 316 | FIFO | 16.939 | 16.164 | 8.446 | 8.607 |
| Alternate | 316 | Weighted | 14.473 | 14.550 | 7.853 | 7.991 |

285 weighted beat FIFO for encode in all 32 paired mixed trials
including first and reused pools. Reuse took 7.8% and 11.0% less
encode time on the two mixes. Planning cost about 0.24 ms. Uniform
short data showed no reliable encode improvement. The custom driver
can choose enqueue order. Frozen lzbench cannot use this improvement
through the per-frame DLL interface. No Silesia timing was inferred.

## 1142 | Independent memory sweep and cutoff checks

Compile stream-check.cpp with the 1138 flags. Use distinct processes
on NL Desktop with 1138's worker counts and affinity masks. Run
stream-check.exe nextM.dll M W <Baseline>/02-medium for M=285,316,
substituting each numeric M in the DLL name. This uses cyclic assignment
and interleaves encode and decode on each worker. Absolute memory differs
from 1140 because this driver uses different buffers and contexts.
Use py -B scratch.py results/1142. All 12 processes restored 610 MB
and produced 245,824,775 bytes each.

| Workers | Peak WS 285 MiB | Peak WS 316 MiB | WS saved MiB | Commit saved MiB |
|---:|---:|---:|---:|---:|
| 1 | 1828.375 | 1827.852 | 0.523 | 0.488 |
| 4 | 1834.312 | 1832.289 | 2.023 | 1.844 |
| 8 | 1841.977 | 1837.902 | 4.074 | 3.988 |
| 12 | 1849.785 | 1843.434 | 6.352 | 6.086 |
| 16 | 1857.414 | 1849.004 | 8.410 | 7.953 |
| 20 | 1865.070 | 1854.645 | 10.426 | 9.934 |

Local stream-check.exe --cutoff next285.dll next316.dll exercises
reused contexts on both sides of the 128 KiB switch, 4 KiB routing
threshold and 4 MiB limit. 44 matching encoded outputs, 88 successful
cross-decodes, 44 bad checksums rejected. This is a focused regression
test and not a proof of equivalence on arbitrary inputs.

Keep 316 as a memory-saving research control alongside 285. Keep
adaptive ordering for experiments on mixed batches. No production
change. The remaining single-worker size and speed gaps cannot be
closed by queue order. Next measure which parts of the general and
text parsers spend work on matches that the entropy coder later discards
or represents inefficiently. Keep the original benchmark order and
charge for any added decisions in the codec itself.
