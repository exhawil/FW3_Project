# 1108–1111 | Keeping the compressed bytes fixed

## Scope and controls

179 routes general data through 175 (six-byte keys, 17 hash bits,
stride two), uses separate text and flat paths and verifies XXH3.
180–202 keep this routing and on-wire format. Only general-data match
search changes. The benchmark still emits parser ID 175. The timed
encoder pays for any scratch initialization. Compare the complete
packed buffer to 179 **and** decode and compare to the input outside
the clocks. All 4,176 sample round trips passed. The later self-test
adds explicit route 74 inputs so a flat random test cannot silently
exercise the sparse path instead of a new parser. It covers sizes from
4 KiB to 4 MiB including both sides of the 128 KiB boundary.

NL Desktop CPU 0. Same 48 blocks, rotation and three-trial per-block
medians as 1092. Report sums of medians. All 16 medium blocks match
the 175 sizes in 1106 plus the nine wrapper bytes. The other groups
also contain blocks using unchanged paths. No Silesia tuning.

## 1108 | Read scheduling

180 specializes the index width and changes loop organization. 181
eagerly checks both candidates with guarded addresses. 182 reads the
next pair after committing both current entries. 183 combines the two.
184 unrolls two iterations. 185 adds eager checks to the first.
186 prefetches the next slots. 187 carries only the next keys.
Both lookups in a pair must precede both stores, even when keys alias.
Speculative stores would change later hits after matching.

Every alternative lost on all 16 medium blocks. The control used
124.562 ms vs 131.096 ms for the best alternative 185. Eager reads and
lookahead together took 162.554 ms. 180 alone cost 138.007 ms, so the
difference to 179 cannot all be attributed to reading ahead. Move the
decision into the index to avoid the dependent read on most misses.

## 1109–1110 | Six-byte comparison in the slot

With a 48-bit input word x, the slot is the high 17 bits of the low
48 bits of x times the pinned odd Zstd prime. Looking at the low 31
input bits as well uniquely determines x. Two words agreeing on these
31 bits differ by a multiple of 2^31. The low 48 product bits then
also differ by a multiple of 2^31. Agreement on their upper 17 bits
requires identical products modulo 2^48. Odd multiplication is
invertible here. Thus a single bit of the 32-bit comparison field
can mark occupancy. This argument only applies to this specific
six-byte hash and slot width. For different widths call the old
parser. Positions are one-based inside the current independent frame.
All previous entries are strictly earlier than the next pair. No
overlapping speculative insertions are allowed. Scratch is cleared
for each routed frame and the source pointer is released on return.

* 188 keeps low 32 input bits and position in 64 bits and still
  verifies the original six bytes. 189 uses an exact check with eager
  range tests. 190 stores the low product instead of the low input.
  191 and 192 use an eight-bit product or input tag plus a 24-bit
  position. A tag hit always needs a full six-byte comparison.
  193 skips six bytes on extension after a table hit, 194 also tries
  both candidates eagerly. The best medium result was 188, 112.090 ms
  vs 125.330 ms for 179. Eager 189 took 127.930 ms.
* 195 replaces 189's eager conjunction with short-circuit checks.
  196 and 197 use an occupancy bit with input or product. 198 also
  tests both sides eagerly. 199–201 remove the upper position test
  from 188, 192 and 191 respectively. 202 starts extension after six
  bytes with 196. Removing checks did not reliably help. No hardware
  counters were collected, so these are code comparisons rather than
  proof of a specific cache or predictor effect.

| 1110, medium 64 MiB | Encode ms | Decode ms | Blocks faster to encode than 179 |
|---|---:|---:|---:|
| 179 | 125.282 | 38.683 | — |
| 188 | 112.392 | 38.517 | 16 |
| 189 | 125.749 | 38.599 | 8 |
| 192 | 117.223 | 38.732 | 16 |
| 195 | 111.988 | 38.495 | 16 |
| 196 | 112.195 | 38.519 | 16 |

All produced 27,680,658 bytes. Choose 195 for the full run for its
range checks and 192 for the smaller table. The 0.207 ms advantage
over 196 is too small to treat as reliable.

## 1111 | Check all four sets and both worker counts

Same 4,000 files and 2.44 GB memory harness as 1107. One warm-up
and four rotations per set, including the checksum. Sum the four set
medians. Each round decodes and compares the entire original. Preserve
the warm-up output of 179 and compare every candidate's block sizes
and compressed bytes to it after timing. Production 1064 (mode 0)
has its own representation and is checked against the original only.
The timing harness allocates extra storage for the comparison and may
affect cache state. Compare inside a run. One- and 20-worker results
agree on sizes. The controls also match 1107.

| Mode | Bytes | 1 encode ms | 1 decode ms | 20 encode ms | 20 decode ms |
|---|---:|---:|---:|---:|---:|
| 1064 | 1,533,264,085 | 1,678.735 | 691.205 | 149.042 | 96.439 |
| 179 | 1,508,939,237 | 1,855.206 | 664.948 | 175.472 | 105.724 |
| 192 | 1,508,939,237 | 1,757.555 | 662.319 | 166.435 | 105.437 |
| 195 | 1,508,939,237 | 1,730.694 | 662.083 | 164.336 | 106.095 |

195 saves 6.71% / 6.35% encode time against 179. Medium alone moved
from 1,171.488 to 1,060.499 ms and 85.779 to 74.159 ms. The decoding
path is unchanged. Do not claim a decode improvement from timing noise.

For memory launch a fresh process per worker count and method. One
610 MB medium round trip per process with full verification but without
the extra compressed reference. Windows process peaks in MiB include
the common input, output, compressed buffer, DLL and per-worker codec
contexts. Working set and commit are distinct. These are process peaks
and not estimates of installed archive app RAM usage.

| Mode | 1 peak working set | 1 peak commit | 20 peak working set | 20 peak commit |
|---|---:|---:|---:|---:|
| 1064 | 1,834.45 | 1,833.05 | 1,968.03 | 1,972.70 |
| 179 | 1,832.01 | 1,832.38 | 1,929.16 | 1,972.11 |
| 192 | 1,832.53 | 1,832.87 | 1,939.10 | 1,982.22 |
| 195 | 1,833.04 | 1,833.40 | 1,949.26 | 1,992.27 |

## 1112 | Scratch reuse

203 keeps 195's private table and shrinks the redundant native hash
allocation for routed frames of at least 128 KiB. 205 also avoids
clearing all 131,072 entries between frames. Each new frame advances
the position bias by 2^22. Subtracting the current bias rejects old
positions by the normal range test. On unsigned wrap erase the table
before reusing positions. The generation test compresses the same
128 KiB input 1,025 more times across rollover, comparing all encoded
bytes with 179. No format or decoder changes.

| Mode | 1 encode ms | 1 decode ms | 20 encode ms | 20 decode ms | 20 peak working set MiB | 20 peak commit MiB |
|---|---:|---:|---:|---:|---:|---:|
| 179 | 1,859.743 | 668.002 | 176.719 | 105.532 | 1,929.11 | 1,972.14 |
| 195 | 1,752.146 | 669.191 | 171.032 | 105.161 | 1,949.19 | 1,992.17 |
| 203 | 1,776.046 | 669.408 | 175.250 | 105.193 | 1,939.35 | 1,982.72 |
| 205 | 1,785.798 | 669.302 | 173.649 | 105.413 | 1,938.92 | 1,982.45 |

All four produce exactly 1,508,939,237 bytes. All 320 set round trips
across 1111 and 1112 passed, plus 16 separate process memory probes.
The two builds show 195 reducing encode time by 5.8–6.7% with one
worker and 3.2–6.3% with 20 relative to 179. These are two observed
deltas, not a confidence interval. The smaller native reservation
saves about 10 MiB at 20 workers but loses encode time. Avoiding clears
did not restore the lost throughput. No causal attribution to the CPU
cache is established by the comparison.

## Decision

Keep 195 as the general-data speed control. Retain 1064 for production.
No new Silesia run. 195 still took 15.294 ms longer than 1064 to encode
and 9.656 ms longer to decode with 20 workers in 1111. Of that encode
gap, 8.636 ms is on random alone, where the new index never runs.
The next independent test should use identical flat output and checksum
and reduce the separate scans for sparse landmarks, copying and hashing.
The prior 1098 chunk-only tests regressed on random with one worker.
Require the full single- and multi-worker comparisons again.

## Reproduction

Use build-frontier.ps1 and the paths in frontier.md. The archived
executables, source snapshots and build commands are under AST Bench/
research1075. Run each sample on CPU 0, passing the Baseline directory
as the first argument to frontier.exe and --ahead, --slots or --present
as the second. Save stdout to results/1108.csv, 1109.csv or 1110.csv.
Use the following commands for each W of 1 and 20. Affinity masks are
1 and FFFFF. Capture stdout to one.csv and multi.csv in the run folder.

    frontier.exe <Baseline> --index W
    frontier.exe <Baseline> --reuse W

Use --index for 1111, --reuse for 1112. For each W run a separate
process with --peak W M instead. Append stdout to peak.csv with
header workers,mode,bytes,peak_ws,peak_commit. In 1111 use M in
0,179,192,195 order. In 1112 use 179,195,203,205.

    py -B look.py results/1108.csv
    py -B look.py results/1109.csv
    py -B look.py results/1110.csv
    py -B full.py results/1111
    py -B full.py results/1112
