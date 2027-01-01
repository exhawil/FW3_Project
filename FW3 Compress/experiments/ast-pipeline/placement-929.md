# AST 920–929 — hybrid processor placement

920 fixed the diagnostic generator include order and added a Windows worker CPU row. Its fields after the label are sample count, initial logical CPU, elapsed thread CPU ns and final logical CPU. Windows CPU accounting is coarse. Endpoint samples do not show every migration. On this i7-12700H the 50 MB medium probe used CPUs 13–16 at the endpoints of unrestricted compression, taking 201–272 ms. Pinning the diagnostic process to CPU 4 took 117–126 ms. The OS reported efficiency class 1 for logical CPUs 0–11 and class 0 for 12–19. This is evidence of placement sensitivity, not proof of what happened in historical runs.

921–924 compared process scope, individual codec worker scope and mixed placement. On medium with 20 workers in 924, the compression medians were 434, 294 and 205 ms for default, all codec workers on the faster class and six preferred workers with the rest unrestricted. The shipped source uses the last policy with a dynamic count of physical cores in the fastest class. No process-wide changes. The CPU sets are scoped to the dispatch. Explicit CPU assignments, restricted process masks, homogeneous and multi-group machines bypass the preference. Other operating systems retain their existing scheduler.

926 found slower parallel restoration on hard and random. 927 keeps normal placement for parallel restoration unless the stored bytes are below about 7/8 of decoded bytes. The cutoff is a heuristic. Unique stripes are counted during index validation.

## Same-binary A/B, milliseconds

928 alternated mode order over four measured pairs after warmup. The control bypasses the new placement constructor. Tree::encode includes metadata and excludes input loading. Each restore checks the output against the input and each run checks compressed record digests. One worker uses the first 16 MiB of the six largest files (96 MiB total). Twenty workers use all 1000 files and 610 MB per set. These two columns are different workloads. Times are medians.

| Set | Encode 1 | Encode 20 | Restore 1 | Restore 20 after encode |
|---|---:|---:|---:|---:|
| Easy | 203.91 → 157.60 | 189.93 → 98.55 | 81.27 → 62.49 | 98.57 → 83.28 |
| Medium | 742.98 → 238.42 | 444.83 → 214.67 | 214.76 → 95.01 | 155.66 → 120.21 |
| Hard | 49.27 → 35.61 | 110.62 → 76.25 | 37.80 → 30.02 | 77.19 → 77.59 |
| Random | 30.29 → 18.93 | 61.37 → 50.28 | 22.91 → 17.33 | 55.18 → 101.97 |

The 20-worker hard and random decoders requested zero placement plans in both modes. Random had two large outliers after compression. 929 held one archive in memory and alternated just restoration for eight pairs, including the same comparison work within the restore timer. Easy went from 98.75 to 82.37 ms and medium from 152.82 to 116.33 ms, each winning all eight pairs. Hard measured 76.03 and 76.19 ms. Random measured 50.43 and 52.20 ms. The cause of the outliers is unresolved. The repeated encode column in 929 is the time for the single shared archive.

All 25 tests passed. Release CLI passed seven cross-version cases against 913, corruption rejection, conflicts and interruption recovery. All 4000 fixed files matched SHA-256 and modification times. Archive sizes stayed at 52,649,374 / 267,259,680 / 598,920,449 / 610,073,755 bytes. Raw results under AST Bench/worker-920 and AST Bench/placement-928. No installer update.
