# Learning on post-parse pairs, 1199–1203

These are trusted-input prototypes. All runs were local on the laptop.
No remote sessions, Silesia runs, competitor measurements, changes
to the installed app or new production formats. Keep 573 and 548.

## Reproduction and accounting

Use the environment in literal-lab.md and the lane573.dll build from
1196 with next573.dll from 1184. SHA-256 of lane573.dll is
40205117b297f0da7d2f2fdcb2c2ed927fb4a2978e8f8c984bc21847bbbae38c.
Compile each C++ driver with /arch:AVX2 in addition to the 1192 flags.
For 1203 also compile lzbench/bench/threadpool.cpp. All take Baseline,
next573.dll and lane573.dll in order. The single-thread drivers pin
CPU 0. The pool pins CPU 0 or mask 0xfffff. Files are read before timing.
Check all decoded bytes outside timing. Measure wall time including
model building, inverse setup, checksum and transforms. Every reported
size includes any method byte, tables and the actual 573 wrapper.
Frame boundaries are provided by the benchmark. The experiment does
not measure a standalone archive, filename index or disk throughput.

| ID | Driver | Raw data | Validation command after python |
|---|---|---|---|
|1199|pair-cost.cpp|[1199](results/1199.csv)|pair-cost.py results/1199.csv|
|1200|pair-stream.cpp|[1200](results/1200.csv)|pair-stream.py results/1200.csv|
|1201|pair-lift.cpp|[1201](results/1201.csv)|pair-stream.py results/1201.csv --lift|
|1202|lift-check.cpp|[1202](results/1202.csv)|lift-check.py results/1202.csv|
|1203|lift-pool.cpp|[1203](results/1203.csv)|lift-pool.py results/1203.csv|

The validators share prior reference CSVs. Snapshots of commands,
driver sources, executables and data are under AST Bench/research1075
by ID. The initial 1201 build predates the optional wider code of
1202. It remains the default in pair-lift.cpp. Shared routines moved
to lift-core.hpp for 1203. The original binaries remain available.

## 1199 | Test the training distribution

The unit here is two adjacent literals in the packed stream after match removal.
Pairing restarts per entropy block and leaves any final odd byte alone.
First run the unmodified parser with a collecting callback, verify
the exact packed bytes against 573, then encode again. Charge the
training pass to each experimental method. Frames without any observed
literals retain the original control entry. Their control timing is
reused, so the totals here are diagnostic sums, not a deployable
two-pass timing for those frames. The decoder rebuilds all mappings
from the prefix. Across 584 frames, 1,526 restored outputs matched.

| Method | Model B | Total B | Encode ms | Decode ms |
|---|---:|---:|---:|---:|
|573|0|1,493,502,341|2039.25|764.43|
|Conditional top 16, global backoff|1,366,842|1,491,969,651|4424.99|844.81|
|Disjoint word swaps, top 512|272,946|1,492,767,512|4370.68|788.17|
|Disjoint word swaps, top 4096|822,370|1,492,961,777|4794.04|791.85|

Map the second byte conditioned on the unchanged first byte, or swap
two complete words if the estimated gain exceeds 32 bits. The latter
uses the product of marginal frequencies to price candidate slots.
Extra word swaps lost more in model cost than they returned. The
conditional map saved 2,019,649 B on medium and grew on easy and hard.
This warrants a single-pass test. It is not a direct percentage
comparison with the smaller 1198 screen.

## 1200 | Train once at the first sequence hook

First block only, minimum 4,096 literals. Include a one-byte tag for
inactive frames. Keep the 573 control unchanged. Try disjoint swaps
between locally frequent values and global targets. Nibble contexts
use AVX2 byte shuffles. Full contexts use independent 16-bit gather
keys. Negative savings mean growth. 3,504 outputs verified.

| Method | Active frames | Net saved B | Medium saved B |
|---|---:|---:|---:|
|Low nibble, one swap|241|−426,232|−405,826|
|High nibble, one swap|254|−97,997|−77,672|
|Byte, one swap|236|442,646|477,649|
|Byte, four swaps|193|613,730|716,084|
|Full top-16 backoff from first block|271|−3,998,783|−3,102,950|

Large rankings from one block do not generalize. The four-swap
version lost 101,123 B in frames whose first block contained fewer
than 16,384 literals. Skip those in the next experiment.

## 1201 | Alternating reversible transforms

Use one layer for odd offsets given the previous even byte. The
optional second layer transforms even offsets starting at 2 using
the already transformed preceding odd byte. Decode in reverse order.
Within a layer all lookups are independent. Transmit only disjoint
swaps as a target byte, 16-bit count and a list of context and
symbol pairs per target. No filename, corpus label or sampling of
validation files enters the decision. Check table collisions and
truncation. Test 33,411 short length/split combinations and reject
an oversized split. All 2,920 full frame restores verified.

| Mode | Targets | Layers up to | Prefix B | Saved B | Medium saved B |
|---|---:|---:|---:|---:|---:|
|1|4|1|59,892|951,814|954,648|
|2|4|2|114,026|1,754,810|1,764,325|
|3|8|1|81,040|1,156,808|1,159,565|
|4|8|2|144,334|1,812,015|1,821,509|

Mode 4 reached 1,491,690,326 B on 2.44 GB. All its net savings
came from medium. Easy and random each grew 146 B. Hard grew
9,202 B. Control always runs first for these single-pass screens.
Use the rotating comparisons below to assess timing.

## 1202 | Wider AVX2 and independent files

Pass six additional paths in [manifest order](results/hold1202.csv).
PresentationCore.xml is from the WindowsDesktop 8.0.34 reference
pack. Use Windows/Fonts for gulim.ttc and System32 for the DLLs.
Treat these inputs as spent. Mode 0 is 573. Modes 1 and 2 are
single-layer, 3 and 4 allow two layers. Even-numbered candidates
use two gathers per 32 bytes and vector maximum with the tie-break
index stored below the frequency. Require the same compressed bytes
for both implementations of each strategy. Check all 65,536 keys.
One warmup and ten rotated measurements each, sum of frame medians.
All 825 restores and byte comparisons passed.

| Mode | Bytes | Encode ms | Decode ms |
|---|---:|---:|---:|
|0|17,180,476|101.980|38.306|
|1|17,074,424|102.131|38.879|
|2|17,074,424|100.644|38.940|
|3|17,024,640|103.584|39.755|
|4|17,024,640|102.437|39.713|

Wider code won 108/150 and 106/150 paired encode trials vs narrow.
All four DLLs shrank in mode 4. The font grew 4,085 B and XML grew
2 B. Mode 4 saved 0.91% overall with 0.45% extra encode time and
3.67% extra decode time. Do not extrapolate this mix to Silesia.

## 1203 | Concurrent decoder check

Pass 1 then 20 as the final argument in separate runs. Append the second
CSV without its header. Use the pinned lzbench queue, 610,000,000 B
medium, 146 frames, warmup and six rotations per method. Use thread-local
scratch and separate contexts. A variable prefix is written immediately
ahead of the payload. The driver passes the start of that complete
frame and its size to any decoding worker. Check every frame size and
prefix length against 1201. All 6,132 frame round trips passed. Median
batch wall times in ms follow. Timings in the raw CSV repeat for all
frames in the batch and must not be summed.

| Workers | Mode | Encode | Decode | Encode wins vs 573 | Decode wins vs 573 |
|---|---|---:|---:|---:|---:|
|1|573|1425.887|539.354|–|–|
|1|One layer|1433.050|560.978|2/6|1/6|
|1|Two layers|1463.556|572.921|1/6|1/6|
|20|573|237.380|66.326|–|–|
|20|One layer|227.619|71.646|5/6|0/6|
|20|Two layers|236.301|74.280|4/6|0/6|

Process peak working set was 1,845.3 and 2,151.2 MiB respectively,
including all input, output, reserved slots and three methods'
contexts. These are not isolated per-codec peaks. Local 20-worker
timings are diagnostic only. No desktop timing while it is in use.
Both variants lost all six parallel decode comparisons. Do not promote.

Next isolate the cost of the copy into separate literal scratch vs
each gather pass on the same streams. Test direct inverse application
only on writable private buffers, preserving raw literal sources,
split handling and bounds. Investigate a second independent sample
to veto a model when its gain does not generalize. Use fresh validation
inputs and retain the frozen Silesia run.
