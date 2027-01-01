# Fused token cost and per-frame timing

1680–1690 and 1692. Clang x64 for Alder Lake on the i7-12700H.
Follow [Fold](fold.md) for the fixed RAM frame plan, private tags
232/233 and size definitions. Keep the original DLLs and Silesia
baseline frozen. No remote, competitor or production work.

## Isolating the writer

[1680](results/1680.csv) reconstructs each 1489 command stream after
restoring its frame, then tries 26 event writers in rotating order within
each section on CPU 0. Independent reconstruction checks every token,
high residual word, frequency bin and final history. Validate both
length mappings for 131,072 possible inputs each and stress short,
very long and repeated distances. One timed call per method and section,
with setup and validation outside. Hard is included in the screen only.
The integrated engine does not send that class through this path.

Mode 65535 calls the actual inline 1670 writer. Mode 32768 simulates
the older logarithmic rank rule with its own token oracle. It does
not measure a 1655 binary. In ticket.hpp, bits 0–1 select history
updates, 4 derives width from the explicit distance in parallel with
rank selection and 8 derives width from the final symbol. Bit 16
loads symbol and width together using an independent length classifier,
32 includes the residual, 64 enlarges the tables and 128 uses a
masked index to avoid a branch. Values are masks. Total ms follow.

|Input|1670|Old rank rule|History 3|Mode 22|Mode 23|
|---|---:|---:|---:|---:|---:|
|Easy|83.089|65.706|74.131|69.431|67.334|
|Medium|210.560|173.766|158.726|147.397|149.132|

23 gives the lower combined time for easy and medium. It uses a
single repeat predicate for the third history register, two small
tables and the explicit-distance width. The rank is still needed
to clear the bypass width at 7 or below. A register hit never has
residual distance bits. The isolated reductions are 18.96% and 29.17%.
The production workload interleaves this code with the Slot parser,
so these ratios do not apply to a whole frame.

## End-to-end experiments

[1681](results/1681.csv) applies mode 23 to 1670. [1682](results/1682.csv)
adds [1656's direct literal gathering](link.md). Both match all 584
independently rebuilt packets. [1683](results/1683.csv) rotates all
three DLLs, with one warmup and three single or six parallel rounds.
Compare all packets bytewise and cross-read both candidates. Each
arm restores its own data. The combined count is 9,636 restores
including warmups, before the cross-reads. Times in ms are medians.
Changes use per-round ratios of elapsed time.

|Class|Workers|Operation|1670|1681|1682|1682 vs 1670|Wins|
|---|---:|---|---:|---:|---:|---:|---:|
|Easy|1|Encode|612.844|604.812|600.825|−0.99%|3/3|
|Easy|1|Decode|221.633|222.169|216.940|−0.14%|3/3|
|Easy|20|Encode|66.635|67.049|66.863|+0.95%|2/6|
|Easy|20|Decode|37.301|36.844|37.020|−0.60%|3/6|
|Medium|1|Encode|1522.234|1516.686|1589.312|+6.54%|1/3|
|Medium|1|Decode|557.671|566.804|594.430|+6.59%|0/3|
|Medium|20|Encode|187.526|186.235|183.954|−2.78%|5/6|
|Medium|20|Decode|67.785|67.514|67.465|+0.48%|2/6|

Medium single decode at 1682 varies from 566.30 to 664.20 ms on
identical packets. Both directions slow in the same round. Keep the
original measurements. To test temporal bias, [1692](results/1692.csv)
rotates the three arms **per frame**, uses all six orders, offsets
the destination by cache lines, pre-fills it and times encode and
decode separately. Compare every encoded byte to 1670 and decoded
byte to the input. CPU 0, 6,132 warmup and measured pack/restore pairs.
Median changes per round vs 1670, all values in percent.

|Input|Operation|1681 wall|1682 wall|1682 wins|1682 thread cycles|Cycle wins|
|---|---|---:|---:|---:|---:|---:|
|Easy|Encode|−0.40|−0.07|3/6|−0.26|6/6|
|Easy|Decode|−0.34|−0.14|4/6|−0.08|5/6|
|Medium|Encode|+0.50|−0.70|5/6|−0.55|6/6|
|Medium|Decode|+0.44|+0.55|3/6|+0.56|1/6|

This replay has a different cache pattern and cannot establish why
the bulk timings moved. The large regression did not repeat. A small
medium decoder cost remains plausible. The isolated microbenchmark
gains mostly disappear in the parser.

[1684](results/1684.csv) reports medium peak process working sets
including data, 604.289 / 604.289 / 604.160 MiB single and 883.852 /
884.090 / 882.082 MiB parallel. [1685](results/1685.csv) covers 768
guarded sections, 3,834 malformed probes, 6,128 bit mutations and
171 guarded frames. [1689](results/1689.csv) compares 18,834 writes,
including exact capacity and one byte short, with an independent
encoder. [1690](results/1690.csv) checks 714 guarded frame/capacity
combinations, 453 private packets and 71 failed capacity requests.

File replays use six rotated measurements and one warmup per frame.
Times are sums of frame medians in ms, encode / decode. Sizes match.

|Panel|1670|1681|1682|
|---|---:|---:|---:|
|[1686](results/1686.csv) mixed|207.034 / 71.151|208.330 / 71.224|207.804 / 71.474|
|[1687](results/1687.csv) binaries|49.632 / 17.783|49.669 / 17.902|49.514 / 17.868|
|[1688](results/1688.csv) text|35.668 / 11.347|35.179 / 11.364|35.167 / 11.443|

Retain 1670 as the control. Use 1682 for the next size experiment,
with and without direct literal gathering. No general speed claim.

## Reproduction

Use [run.md](run.md) and the per-ID AST Bench/research1075 snapshots.
Use br<ID>.cmd for the two DLLs. SHA-256 follows.

* 1681 1003258A72F0147858B5AE6B8D0A5E7398CA96165359F1A42F0C12124B9CE779
* 1682 5E3D814532B1B643314EE650AB23C816DB406AE525956AE53515EB74EB30AC55

Run lab<ID>.cmd then rank<ID>.exe. Redirect output to results/<ID>.csv.
1680 takes Baseline and 1489. 1681 and 1682 take Baseline, 1489 and
their own DLL. 1689 takes no arguments. 1690 takes 1670, 1681, 1682.
1692 takes Baseline followed by those three. Verify these with
`py -B ticket-check.py results/<ID>.csv`. For 1683–1688 follow
[join.md](join.md) using 1670, 1681, 1682, panels 1524, 1662 and
1607, and weave-check.py. Append the raw log path for 1683.
