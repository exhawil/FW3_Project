# AST 935–943 — mixed records during verification and RAM restore

935 traced the 610 MB hard set. About 240,740,352 bytes of unfiltered stored pages in mixed records were copied by the one-worker restore but borrowed at 20 workers. Another 222,355,191 stored literal bytes were decoded as views before reconstructing references. These are engine counters, not a disjoint partition of the final output. 935–936 tried combining tag and content checks for mixed frames, with inconsistent results. 937–938 tested reordering large stripes and restricting decoder width. Neither was adopted.

The verifier can consume multiple validated views without making any file writes. The scheduler now permits mixed views there and on ordered multi-file RAM restores with at least eight available lanes. The existing file extraction threshold of 16 remains. The engine still checks every frame, reconstructs references from earlier pages, and verifies the complete record before any sink callback. The new memory test uses a borrowed page and a second page referencing it. It checks fallback on machines without view support and zero calls on a bad suffix or wrong record digest.

## Measurements

939 compared restored slices directly with originals. Its raw mode label collapsed both modes to zero, so the w-prefixed CSVs reconstruct mode from the alternating trial and visit order. 942 used explicit labels and timed actual RAM copies, checking every byte afterward. Two runs of six and ten pairs on the full hard set yielded the following pooled medians. The 1 and 4 worker changes were rejected.

| Workers | Previous ms | Candidate ms | Faster pairs |
|---|---:|---:|---:|
| 1 | 117.72 | 130.09 | 4/16 |
| 4 | 101.83 | 102.80 | 6/16 |
| 8 | 97.83 | 95.22 | 8/16 |
| 12 | 120.42 | 98.38 | 9/16 |

940 tried enabling mixed views on disk at every width. Two 100 MB files with 20 workers regressed from 126.97 to 134.20 ms. This option was dropped. 941 measured the CLI test command on those files at 85.93 → 72.79 ms with 20 workers, winning eight pairs.

943 compared the final Release CLI with 933 using the same archive of 1000 hard files and warm OS caches. Timings include process startup and archive reads. Eight alternating pairs after warmup. The most consistent improvement was at 20 workers. No claim of faster 20-worker extraction.

| Workers | Previous ms | Final ms | Faster pairs |
|---|---:|---:|---:|
| 1 | 316.68 | 283.37 | 5/8 |
| 8 | 158.09 | 155.44 | 3/8 |
| 20 | 152.99 | 141.03 | 8/8 |

25 tests passed. Release CLI cross-decoded seven cases with 933, rejected corruption, passed conflict and recovery tests, and matched SHA-256 and timestamps across all 4000 files. Compressed sizes remained unchanged. Raw data under AST Bench/mixed-read-943.
