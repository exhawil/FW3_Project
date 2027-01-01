# Original record digest timing, 1059–1064

1059 counted logical buffer writes in 610 MB RAM archives. After reference
splitting, easy gathered 412,420,722 bytes into scratch and medium gathered
501,564,718. In 1060 only 6,743,037 and 3,177,638 bytes respectively belonged
to frames with one nonempty source range. These counts do not measure DRAM
traffic. Bypassing single-range copies has limited potential here.

Instead, hash the original bytes just after a filter or reference scan,
before encoding the transformed payload. Advance the record accumulator for
intermediate frames and save the final digest on a tagged last frame.
Do not use value_or(record.finish()) because it evaluates the fallback
even when the digest is available. Unmodified frames retain paired checks.
Asynchronous jobs still report the original bytes after handoff.

1061 and 1062 tested intermediate frames with opposite starting orders.
At 20 workers, easy time fell 3.1% and 2.7%, medium 1.3% and 2.2%.
1063 compared early finalization against early intermediate checks alone.
1064 compared the combined change directly against the original order.
Do not sum the separate timings.

## 1064 on Core Ultra 7 265K

1,000 files and 610,000,000 bytes per set. Single diagnostic executable
with alternating order after one warmup pair. Times are median ms from
resident input to completed RAM archive, including metadata and index.
Each encode was followed by a size check, compressed record digest comparison
and full restore with byte comparison outside timing.

| Set | Workers | Original | Combined | Faster pairs | Archive bytes |
|---|---:|---:|---:|---:|---:|
| Easy | 1 | 482.880 | 481.478 | 2/4 | 52,647,496 |
| Medium | 1 | 973.255 | 970.510 | 3/4 | 267,257,680 |
| Easy | 20 | 40.312 | 39.120 | 8/8 | 52,647,496 |
| Medium | 20 | 73.414 | 71.983 | 8/8 | 267,257,680 |
| Hard | 20 | 38.182 | 38.189 | 5/8 | 598,918,566 |
| Random | 20 | 31.571 | 31.603 | 4/8 | 610,072,001 |

The repeatable benefit was concentrated on parallel easy and medium.
No claim of a general single-worker, disk or decode speedup. The local
frame test now compares the returned digest directly with the original
input, independent of serial/parallel equivalence. Rebuilt six affected
pipeline targets and passed 25/25 tests. Logs and diagnostic sources are
under AST Bench/copies-1061 and AST Bench/digest-1064.
