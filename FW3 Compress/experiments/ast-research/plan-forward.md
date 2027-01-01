# Forward selection of raw literal ranges, 1964–1970

Local i7-12700H, experimental 4 MiB RAM frames. Continue the
[mixed literal tests](literal-frame.md). No release or Silesia change.

## Where the time went

[1964](results/1964.csv) instrumented and [1965](results/1965.csv)
uninstrumented replays use the same sections, warmup and five rotations.
[plan-grid.py](plan-grid.py) reconciles the wire changes with 1948 and
1959. Medium class, summed section times, median across passes.

|Mode|Raw cutoff|Search limit|Calls|Mixed|Bytes vs 1929|Encode ms|Restore ms|
|---|---:|---:|---:|---:|---:|---:|---:|
|4|1/32|1/8|579|475|−5,903|210.946|155.616|
|6|1/64|1/8|642|533|−50,263|212.724|155.501|
|7|1/32|1/6|1697|988|−56,525|214.649|153.921|
|5|1/64|1/6|1760|1046|−100,885|220.386|155.071|

Lowering the cutoff saves 44,360 bytes and widening the search saves
50,622 bytes independently on this input. Mode 5 visits 41,238,623
tokens. Its score table, cost walk, backtracking and emission consume
0.233, 19.998, 1.339 and 2.221 million TSC ticks respectively.

## Eliminate backtracking

[plan-forward.inc](plan-forward.inc) tracks the cost of ending raw minus
ending coded in quarter bits. Add 31 times expanded length minus four
times encoded bits for each full 64-token group to the previous difference
clamped to [0,192]. Below zero both continuations prefer raw. Above
192 both prefer coded. Commit pending groups at those strict crossings.
Leave ties open and finish an unresolved tail coded. Store only raw
ranges with their byte offsets. At most 1,024 ranges require 12 KiB.

[1966](results/1966.csv) rotates seven paths for seven passes after
warmup on 1,782 eligible sections. Check the raw prefix and retained
tokens. [plan-race.py](plan-race.py) computes paired time differences.
On medium, scalar forward, four accumulators and gather reduce planner
ticks by 7.88%, 7.83% and 9.31%. Pricing four groups in advance reduces
ticks by only 1.51%, 5.64% and 5.22%. These are isolated planner times.
[1967](results/1967.csv) and [1968](results/1968.csv) try sampling every
8th, 16th or 32nd group before scanning. Medium section encode savings
under 0.5% in the scalar build reverse in the gather build. Reject this
shortcut. See [plan-pilot.py](plan-pilot.py).

[1969](results/1969.csv) checks six methods on 177,156 short cost arrays
and 260 larger cases, including ties and maximum fragmentation.
[1970](results/1970.csv) uses the scalar forward path in mode 5. All
584 frames restore exactly. The driver records 584 wrong-reader and
1,448 malformed rejections. The frame ledger matches 1959 exactly,
including all sizes and tags. This comparison does not hash packet bodies.
Total 1,485,476,284 bytes. Compare [1088 sizes](mix.md#cumulative-size-on-the-fixed-development-panel)
only across machines. The 2,440,000,000-byte panel is for development.

## Replay and checkpoint

Use archived drivers and dependencies under Documents/FW3 Data/FW3
Compress/AST Bench/research1075/<ID>. Save stdout separately. For
1964–1968 run rank<ID>.exe with Baseline and duo1929.dll, for 1969
run rank1969.exe directly, for 1970 run rank1970.exe with Baseline,
duo1929.dll and duo1970.dll. Each analysis script takes the results
directory. Keep 1929 and 1959.

## Whole-codec decision, 1971–1975

[1971](results/1971.csv) runs legacy mode 5 (selector 11), forward 5,
6 and 7 in one DLL. Both mode 5 paths must match the archived 1957
mode 5 packets byte for byte. Compare all other outputs with their
own references. Use the same eight balanced rotations as 1958 after
warmup, 21,024 frame restores. Median paired time change for forward
5 against legacy 5. Both arms use the same decoder.

|Class|Workers|Encode|Worker encode cycles|Restore|
|---|---:|---:|---:|---:|
|Easy|1|+2.51%|+1.34%|−3.21%|
|Easy|20|+0.88%|+0.60%|−0.47%|
|Medium|1|+1.01%|−0.38%|+1.65%|
|Medium|20|+0.11%|+0.93%|+1.27%|

[1973](results/1973.csv) replays hold1960 in the same file order,
alignment rotation and run counts. Across 67 files the two mode 5
outputs match and encode/restore change by −0.13%/+0.30%. Modes 6
and 7 cost 5,155 and 14,447 more bytes. The isolated speed gain
did not carry through. Retain the reverse mode 5 path for the
[next series](island-cluster.md). The changes on a common decoder
show the importance of noise and measuring the whole codec.

1972 matches the 1961 alias and damaged section ledger. 1974 matches
all 714 rows of 1962. 1975 fresh process medium peaks including buffers
in MiB move 604.414 to 604.453 and 882.539 to 882.742, one sample each.
Replay batch1971.exe with Baseline and DLLs 1929, 1957, 1970. Convert
stdout via match-mix.py results/1971.csv 1971.raw. For 1972 use the
1961 recipe, for 1973 the 1960 recipe with 1970, for 1974 use 1970
twice. For 1975 run mem1963.exe with Baseline, DLL and label (1957
with 19575, 1970 with 19705) at one then twenty workers.
