# AST 1065–1069 — reference gathering

Core Ultra 7 265K, 610 MB RAM sets of 1,000 files each. Timed complete
archive encodes after one warmup pair, alternating order. Each result was
restored and compared with its input. 1065–1066 also checked equal archive
sizes and compressed record digests across variants. 1067 and 1069 changed
the split decision, so these checks were made within each variant.

1065 replayed gap commands in 16 KiB tiles and advanced the original
record digest after each tile. 1066 shared the 64-byte copy and XXH3
accumulation loop for whole 1 KiB units, handling partial units separately.
Both experiments applied only to eligible non-final frames. At 20 workers
medium took 72.562 → 72.368 ms (3/8 faster pairs) and 71.237 → 72.867 ms
(2/8). At one worker neither approach improved the median.

## Measuring the cost of a split

1068 ran a second encoder on the original input of eligible split frames
of at least 256 KiB without filters, Store, local plans or prepared blocks.
Count the extra two bytes and nine bytes per reference in the split path.
The table describes this subset only. Copy counts are logical scratch
bytes, not DRAM traffic. The alternative encoder is diagnostic only.

| Set | Frames | Plain smaller | Net bytes saved by splitting | Maximum further saving by choosing smaller |
|---|---:|---:|---:|---:|
| Easy | 357 | 103 | 498,368 | 18,576 |
| Medium | 483 | 93 | 8,557,443 | 64,689 |
| Hard | 54 | 17 | 302,976 | 9,067 |
| Random | 0 | 0 | 0 | 0 |

1067 skipped splits saving less than 1/256 of the frame before coding.
1069 deferred the first gap copy and skipped a single match shorter
than 1,024 bytes for fast_code and compact. Predicted size changes from
1068 matched the complete archives for both rules. Positive means larger.

| Run | Set | Scratch bytes avoided | Archive change | Median ms at 20 workers | Faster pairs |
|---|---|---:|---:|---:|---:|
| 1067 | Easy | 127,409,056 | +18,044 | 39.177 → 39.457 | 2/6 |
| 1067 | Medium | 140,462,176 | +13,993 | 70.968 → 71.743 | 1/6 |
| 1067 | Hard | 28,268,081 | +3,491 | 38.262 → 37.736 | 5/6 |
| 1069 | Easy | 18,592,094 | −222 | 39.576 → 39.572 | 2/6 |
| 1069 | Medium | 19,912,756 | −14,205 | 72.023 → 71.251 | 3/6 |
| 1069 | Hard | 5,240,742 | +2,031 | 37.787 → 38.006 | 3/6 |

1069 medium at one worker took 965.337 → 965.818 ms (2/4 faster).
Keep 1064. Avoiding scratch copies by rejecting weak splits did not
reliably speed up the complete encoder. Local results, diagnostic sources
and analyze.py are in AST Bench/gather-1069.
