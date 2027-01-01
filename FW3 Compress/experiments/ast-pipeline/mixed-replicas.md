# AST 836 — mixed replica scheduling

The original three probes at zero-based columns 16, 48 and 80 for 96
leaves could all observe the same parity. Shift the second probe when
needed. When the comparisons disagree and the read budget permits,
compare corresponding leaves in the first two folders. Put shared leaves
together by name and keep the remaining leaves in their original order.
One destination function maps both metadata and previously read bytes.
The decoder and history window size are unchanged.

The operation retains the 8 MiB input budget and 32 serial probe limit.
The bounded refinement permits up to 512 saved positions in total. Each
file is supplied once. Disk reads use up to 12 requested workers during
refinement. Resident input is borrowed serially. If refinement cannot fit,
use the initial vote. Unanimous samples can miss mixed data, and two
folders may not represent later revisions. Matching samples only influence
order. Byte comparisons still establish every copy.

## Memory experiment

Toggle the 834 scheduling decision versus 836 in one executable. Twelve
alternating pairs after warmup, median ms. Eight folders of 96 × 10,000
bytes from the random control. A shared leaf uses the same seed file in
all folders. A local leaf uses the folder seed with byte 480 set to its
column. Decode timings include byte checks, excluding metadata parsing.

| Pattern | Encode 1 | Encode 20 | Restore 20 | Archive bytes |
|---|---:|---:|---:|---:|
| Even shared | 1.308 → 0.946 | 1.588 → 1.485 | 1.172 → 1.069 | 3077795 → 682735 |
| Odd shared | 1.501 → 0.935 | 1.476 → 1.330 | 1.273 → 1.072 | 4210268 → 682738 |
| First half shared | 1.468 → 0.870 | 1.622 → 1.322 | 1.231 → 1.039 | 4050604 → 682716 |
| Unrelated | 2.276 → 2.285 | 1.782 → 1.733 | 1.355 → 1.340 | 7722876 → 7722876 |

## CLI 834 → 836

Nine alternating pairs at 20 threads on generated mixed folders with even
leaves shared. Warmup used cross-version extraction in both directions.
Timed runs used each build's own decoder. SHA-256 and timestamps verified
outside timing. Median ms, process startup and disk I/O included.

| Bytes per file | Encode | Restore | Archive bytes |
|---|---:|---:|---:|
| 10000 | 36.977 → 36.659 | 106.902 → 107.258 | 3077925 → 683075 |
| 32768 | 36.984 → 37.471 | 106.282 → 109.057 | 9999409 → 2140232 |

The disk benefit was concentrated in size. Fixed single-directory 610 MB
sets bypass grouping. Five warm pairs gave 166.29 → 168.40, 262.06 →
261.95, 232.68 → 230.95 and 227.21 → 226.64 ms in easy to random order,
with unchanged logical fingerprints. 834 restored all 4,000 files with
matching hashes and mtimes. All 25 CTest cases passed including single
and multithreaded callback counts. Release selected extraction for both
leaf types, interruption, recovery and corruption checks passed.
Raw data and harnesses are under AST Bench/mixed-replicas-836.
