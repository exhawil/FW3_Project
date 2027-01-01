# Literal inverse costs and independent lookups, 1195–1198

Local, in-memory, CPU 0. Reuse the 1181 development screen, excluding
profile 42. This leaves 35 frames of 4 MiB each. Each trial compares
every output byte. Times below sum the median of timed runs for each
frame, excluding one warmup. These are exploratory measurements on
trusted inputs. No Silesia measurement, peak memory test or release change.

## 1195 | Where the decoder spends time

Build rank-cost.cpp as for 1194. Pass Baseline, next573.dll and
rank573.dll. Check [1195.csv](results/1195.csv) with rank-cost.py.
Seven timed rotations, 1,960 verified decodes including warmup.
This diagnostic reports payload bytes without the separate model.

| Decode path | Total ms |
|---|---:|
|573|75.846|
|Instrumented, inactive|81.488|
|Build table only|84.537|
|4 KiB identity table|126.178|
|64 KiB identity table|134.392|
|1193 trained table ready|133.376|
|1193 with setup|136.222|

Table setup took 2.883 ms. Even an identity lookup with the original
compressed stream cost 52.904 ms extra at 64 KiB vs inactive.
The run hook and dependent lookups together dominate. This test does
not isolate the latency of a single instruction.

## 1196–1198 | Can independent lookups retain the size benefit?

Build 573 as in 1192 with -LaneLab (1196) and separately -HeadLab
(1197). The first decodes the packed literal stream before copying
matches and can join split buffers. The second limits the transform
to a run prefix and tracks remaining prefix length across splits.
Compile lane-trial.cpp with /arch:AVX2 in addition to the 1195 flags.
Pass Baseline, next573.dll, rank573.dll, lane573.dll and head573.dll.
Check [1198.csv](results/1198.csv) with lane-trial.py beside 1195.csv.

Three timed rotations. All 1,540 round trips passed including warmup.
Scalar and vector pair results matched for all 65,536 lookup keys,
33,411 length and split combinations, and the encoded payloads.
The pair decoder encountered 15 split blocks per sweep. Count model
and mode bytes, training, and inverse setup. Modes 0 and 7 are fixed
controls with no prefix. Methods 8–10 currently build an unused
top-16 model during sampling, inflating encode time only.

| Mode | Strategy | Bytes | Encode ms | Decode ms |
|---|---|---:|---:|---:|
|0|573|44,049,869|233.148|78.712|
|1|Previous raw byte|43,655,768|310.748|142.579|
|2|Run prefix 1|44,221,686|271.952|93.004|
|3|Run prefix 2|44,224,285|275.198|98.939|
|4|Run prefix 4|44,196,764|283.773|106.464|
|5|Pairs, scalar|44,332,817|260.307|93.826|
|6|Pairs, AVX2|44,332,817|247.249|87.392|
|7|Contiguous copy only|44,049,869|215.553|79.852|
|8|Keep 2 high bits|44,296,340|254.725|90.548|
|9|Keep 4 high bits|44,353,025|254.135|91.837|
|10|Keep 6 high bits|44,742,919|256.650|92.000|

AVX2 reduced pair decode time by 6.86% vs scalar. The payload alone
still grew by 130,593 bytes vs 573 before 152,355 bytes of prefix.
Prefix 4 saved just 5,460 payload bytes. The only net saving cost
81.14% extra decode time. Experimental controls differ in code layout
and encode timing even when producing identical output. Do not infer
a production speedup from the copy control.

Keep 573 and 548. Before further SIMD work, measure whether the actual
post-parse literal pairs have useful conditional entropy after charging
for their model. Raw adjacent samples can span bytes removed by matches.
Treat this as a hypothesis. Keep the independent validation set separate.
