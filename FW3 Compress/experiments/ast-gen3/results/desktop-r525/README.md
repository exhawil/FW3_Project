# AST Gen3 R525-557. Sparse masks and narrow residuals

**Adopt R557 for private resident research on R514** (aa15c3e). The [patch](R557.patch) changes engine.hpp, plan.hpp and route-run.hpp. Private record kind 17 needs the new stream reader. The installed application, archive format, generation trees, file scheduler and MSI are unchanged. The Release DLL remains the backend.

## Confirmatory measurement

D588 ran on NL Desktop, Core Ultra 7 265K. Windows WIC decoded the installed wallpaper images to 32-bit BGRA before timing. The sorted paths are read from the front, middle third and back, finishing the last image after reaching 192 MiB. The driver checks the outer samples remain within the outer thirds. The middle was withheld from tuning this round. It appeared in older research. Distinct files may depict the same scene.

Each process warms both arms then measures eight alternating pairs. Pack includes resident planning, worker scheduling and framing. Restore includes integrity checks. The full byte comparison and original digest recheck follow the timers. Sizes count all private stream bytes. Disk access, JPEG decoding, the persistent file catalog and app startup are excluded. These results apply to decoded pixels. They say nothing about compressing JPEG files directly.

| Input | Raw B | R514 B | R557 B | Smaller | 20 pack ms | 20 restore ms | 1 pack ms | 1 restore ms |
| --- | ---: | ---: | ---: | ---: | --- | --- | --- | --- |
| Front | 227728000 | 23422335 | 20599495 | 12.05% | 20.229 to 19.452 | 12.158 to 12.193 | 175.768 to 164.996 | 73.281 to 67.418 |
| Middle | 221208960 | 29740708 | 26437065 | 11.11% | 21.822 to 22.409 | 12.143 to 12.072 | 197.808 to 188.368 | 75.565 to 70.390 |
| Back | 208470528 | 23598949 | 19549050 | 17.16% | 21.805 to 19.663 | 13.879 to 12.115 | 178.187 to 151.845 | 70.717 to 64.147 |
| Synthetic raster | 213909504 | 70521249 | 23667873 | 66.44% | 38.612 to 17.361 | 17.547 to 12.417 | 414.385 to 103.460 | 140.290 to 49.775 |

Cells show separate medians. Across the three real inputs the output fell from 76,761,992 to 66,585,610 bytes (13.26%). Across 24 pairs the sums fell 4.43% pack and 4.63% restore at 20 workers, with 17 and 16 wins. At one worker the sums fell 8.27% and 8.37%, with 23 and 24 wins. Middle parallel pack lost 1.80% by paired median. The back group drives much of the parallel gain.

D590 covers the four standard 610 MB panels, the Silesia tar and seven system samples. All 12 matched the R514 lengths and stream fingerprints. Summed time across 48 pairs changed by -0.71% pack and +0.49% restore. No general speed or ratio win established. D591 tests ten synthetic 64 MiB inputs. The four-step walk fell from 67,111,124 to 12,762,640 bytes, pack from 10.170 to 6.852 ms and restore from 3.330 to 2.696 ms. Sparse output stayed the same size with a slower median restore (2.009 to 2.145 ms). Index restore also lost about 1% by paired median.

D592 measures peak process working set in separate fresh 20-worker processes, one warm and two timed iterations each, including resident buffers and both pools. Front, middle and back rose by 11.61, 10.73 and 19.01 MiB. Raster rose 6.42 MiB. Walk and near fell by 72.80 and 66.96 MiB. Medium changed by +0.81 MiB. This is a small sample of whole-process peaks.

## How it works

The existing alignment, minimum length and fourth-byte checks still apply. Estimate changes using both raw and green-relative differences on 512 sampled records. Prefer the sparser predictor. Every fourth byte is verified during the full pass. A failed sample prediction cannot authorize losing input bytes.

For the sparse path separate flags, masks, middle-channel values and outer-channel values. Gather and scatter from independent prefix popcounts with BMI2. The scratch area reserves 3468 bytes per 4096 plus 16 bytes for two independent tails. For transformed lengths at least 32 KiB, keep the backend result only when smaller. The final 22 bytes hold the original digest, transformed length or zero, map length, middle length, mode and constant fourth byte.

For dense small changes with substantial variation use 2 bits for -1 through +2 or 3 bits for -4 through +3. Stream directly into the output with ordered position and byte exceptions capped at 1/64 of the original size. Overflow falls back to raw-channel sparse coding. The reader checks range, order, exact stream consumption and the reconstructed digest. No filename hints or extra user choices. The internal strata flag selects R514 for paired controls.

## Experiments

* D580 measures actual job boundaries. Among nonzero deltas in kind 12, 50.28% and 55.55% were unit changes on the two development groups.
* D581 R525-528 separates values, flags, channels and changes the backend cutoff. Discard arm 3 from this early sweep. Its first gather tail could overwrite the second at maximum density. D582 R529-534 isolates both tails, uses independent offsets and tests separate channel masks. Splitting masks bought a small extra reduction on photos but lost bytes against shared masks on sprite and raster.
* D583 R535-543 sweeps the density ceiling from 768 to 1536 in steps of 96. At 1536 the synthetic audio buffer grew by 9,541,758 bytes. Keep headroom at 1344. D584 R544-550 compares raw and lifted deltas then biases selection by 0 through 128 changes. Raw alone enlarged the front sample by 2,489,829 bytes. Fewest changes handled both. Walk became smaller but much slower.
* D585 R551-552 tests a strict two-bit predictor. The exception estimate rejected the intended inputs. D586 R553-554 permits +2 and more sampled exceptions while requiring variation. The five-step near case still took more than twice the R514 pack time. D587 R555-556 adds a three-bit path. Near fell from 21.379 to 6.883 ms. D588-594 R557 freezes the rules and writes bit planes directly to the packet. The earlier screening programs exist for reproducibility only.

## Verification and replay

The timed harness made 1,681 full comparisons including warmups, 518 in the final series. D593 switches between one and twenty workers across encode and decode in both directions. D589 checks 120 guard-page round trips including all four modes, raw and backend packets and fallback. It rejects 949 invalid streams including resealed edits. D594 adds 312 guarded transform round trips, 864 invalid length rejections and 12 exact exception overflow tests. These checks cover specific cases and do not prove correctness for every input.

Run python -B report.py for audits. Row summaries show arm, job count, byte saving, then median ms, paired median time saving and wins for each phase. Run python -B reference.py with a fresh absolute directory to replay the adopted headers. All 12 headers matched the measured build byte for byte. To build each research executable run its matching Python generator with a separate fresh absolute directory followed by its PowerShell script with that directory. Use the Release dependencies from desktop-r461. D-number command files reproduce the staged run.cmd beside AST948Bench1231. inventory.txt records staged hashes before text normalization. No binaries or source data are redistributed.
