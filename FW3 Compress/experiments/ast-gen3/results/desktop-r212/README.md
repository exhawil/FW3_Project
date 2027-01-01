# Gen3 R212-219. Read the last small files into their final buffer

**Adopt R219 for Gen3 input scheduling research.** Parent 23cca13, NL Desktop, Windows NTFS, Samsung 990 PRO, Core Ultra 7 265K, 20 requested workers except for safety checks. R210 remains the control. R169 remains the restore reference. Only experiment sources and results change. No format, codec, product or MSI changes.

## D349. Does waiting after extraction help?

R212 adds timing records to R210. Restore an unused tree, wait 0, 250 or 2000 ms outside the timing interval, compress, then immediately compress again. Two rounds each on easy and hard. In [events.csv](events.csv) the columns are panel, round, delay in ms, pass, entry id, size, open start and finish, demand start and finish, reopen and check duration, elapsed to end of encoding. Times from pack setup in microseconds. A zero start and finish means demand opened the file. The small summary rows replace id through reopen duration with the label small, file count, summed and maximum waits, first demand, last acquisition and total reopen time.

For the sixth file in easy, a 50 MB input, first open took 493.62 and 429.68 ms without added delay. At 250 ms these values were 429.71 and 485.29 ms. At 2000 ms they were still 440.70 and 420.10 ms. Reopens on subsequent packs after that delay took 62 and 160 microseconds. Waiting for two seconds did not eliminate the first access cost. No inference about which Windows component caused it. The candidate never sleeps.

## Screening

D350 and D351 reversed input and arm order. Four 610 MB panels, one round per launch. R213 reuses a separate reader team across groups. R214 starts the speculative window before codec initialization. R215 combines both. First-pack elapsed sums fell 5.75%, 5.26% and 4.50% against the R210 branch. Easy alone accounted for most of the change. All three lost 7/8 immediate repeats, with elapsed sums up 6.81%, 5.40% and 8.25%. Keep only as experiments. Peak and CPU measurements were sampled every 5 ms through D350. D351 onward uses the final process CPU time after exit and still samples handles and working set.

D352 gathers an independent suffix concurrently with the preceding input group. One screening round per panel. Savings vs the R210 branch and largest observed first-pack working set follow.

| Arm | Suffix lanes | First | Repeat | Peak MiB |
| --- | ---: | ---: | ---: | ---: |
| R210 | 0 | - | - | 367.23 |
| R216 | 8 | 8.29% | 6.91% | 374.27 |
| R217 | 16 | 3.09% | -2.42% | 385.46 |
| R218 | 20 | 5.69% | 7.63% | 386.78 |

R218 allows up to 24 lanes limited by requested workers. R216 was selected for the clean build to limit memory pressure and competing reads. The screening gains were larger than those in subsequent pairs.

## R219

[candidate.py](candidate.py) generates private changes to archive.cpp, stream_api.hpp and stream.cpp. For at least eight workers, the penultimate gather can start real reads of a trailing run of at least 128 complete files of at most 128 KiB each, skipping directory markers and any file already spanning the boundary. The remainder must fit in 32 MiB, and the validated open window must cover all remaining rows. The reader assigns disjoint byte spans of the final buffer to a team of up to eight workers. The last gather reads the other spans and joins the suffix before returning it to the codec. It releases the superseded regular buffer. No extra payload copy or reordering of the archive. The existing speculative opener, codec team and current gather can run at the same time. Eight is a limit for this team only.

Reusing the existing take operation preserves the version checks on reopen. A completed read can now close one group earlier. As before, the archive reflects the contents at read time and provides no snapshot against later edits. A failed suffix task is joined and propagated before the final group can be encoded. If buffer allocation with nothrow or async startup fails, the regular path can read the suffix. Allocation of the slice list can still throw. The extra buffer can briefly consume up to 32 MiB plus bookkeeping, even when the observed peak is lower.

## D353 and D355. Separate binaries

Fresh means the first pack of a separate new tree restored by 1.1.80. Repeat uses the same tree immediately afterwards. No cache reset. Both timings include process launch and exit. Reverse arm order between rounds, reverse panel order and starting arm between launches. Per-panel sums over four pairs in ms. Positive savings favor R219.

| Panel | R210 first | R219 first | Saved | R210 repeat | R219 repeat | Saved |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Easy | 2159.62 | 2068.24 | 4.23% | 579.69 | 547.27 | 5.59% |
| Medium | 1798.44 | 1741.29 | 3.18% | 933.99 | 869.69 | 6.89% |
| Hard | 1433.27 | 1429.15 | 0.29% | 966.69 | 1006.43 | -4.11% |
| Random | 1466.09 | 1348.41 | 8.03% | 1010.07 | 954.72 | 5.48% |
| All | 6857.40 | 6587.09 | 3.94% | 3490.44 | 3378.11 | 3.22% |

First pack won 12/16 with median paired saving 5.47%. Repeat won 9/16 with median paired saving 4.63%. Hard repeat lost 3/4. First peak handles rose 215 to 219 and repeat 200 to 215. Peak working sets were 366.80 vs 363.11 MiB first and 346.01 vs 348.32 MiB repeat. CPU sums were 19.16 vs 18.84 seconds first and 19.55 vs 19.98 seconds repeat. No claim that R219 eliminates slow opens.

## D356 and D357. Separate library layout

Use 512 Windows libraries (189,502,248 bytes) copied to neutral .bin names on the same drive. Seven large files and 505 small ones. The two layouts preserve the bytes and move the small files from the end to the front. An instrumented build confirmed all 505 were admitted at the end, with a 21,730,088-byte final buffer. None were admitted when placed first. Reverse layout and arm order between launches. The same files may appear in earlier Windows tests. No tuning used these runs.

| Small file position | First R210 / R219 ms | Saved | Wins | Repeat R210 / R219 ms | Saved | Wins |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| End, active | 2129.85 / 2188.29 | -2.74% | 2/6 | 750.42 / 681.89 | 9.13% | 6/6 |
| Front, inactive | 2349.68 / 2288.77 | 2.59% | 4/6 | 780.18 / 795.94 | -2.02% | 2/6 |

Differences on the inactive path show that small gains are difficult to attribute. The practical next question is whether to withhold early reads when the speculative queue has not yet reached the tail. Compare against both R210 and R219, including active first access and inactive controls.

## Integrity

Across the eight timed launches, all 232 archives matched the corresponding Release output byte for byte. D349 and D350 used SHA-256 and fc /b. D351 onward used [equal.cpp](equal.cpp) to compare each byte in both archives with the reference in one pass. All standard panel archive hashes matched the D299 values. Source tree verification includes file contents and modification times outside the timed region.

D354 [recovery](safety.txt) covered blocked input, forced termination, one temporary cleaned on restart, exact output at 1, 3, 4, 5, 8, 20 and 32 requested workers and 1,240 files restored by Release with times and an empty directory. The gated test rejected four changes between early close and reopen. [Routing checks](suffix.txt) verified 127, 128 and 129 files at 7, 8 and 20 workers and a blocked final source. D358 [size boundaries](limits.txt) covered 32 MiB minus one, exact and plus one. A real byte-range lock on the last byte of the last file forced a read failure in both trial and instrumented builds. Neither left an archive or temporary. Unlocking restored exact output. Negative controls also verified comparator rejection of a one-byte change and a length mismatch. No power-loss, disk-full or POSIX runs in this series.

## Reproduction

Use Release dependencies at the parent revision and separate empty scratch folders under the AST Bench temp directory. Each PowerShell builder takes one absolute scratch path. Use the [inventory](inventory.txt) and D<number>.cmd as run.cmd under a fresh Gen3D<number> Transfer folder next to AST948Bench1231. Keep the task-local D numbers unique. Commands with numbered branches require the provided driver to set AST_TRIAL. Use the same Release CLI and DLLs for every arm.

- D349 uses meter.ps1. D350/351 use screen.py and crew.inc with the meter.ps1 generator name changed to screen.py. D352 uses ahead.ps1.
- D353-358 use candidate.ps1. Reference ref.exe is trial.exe from ../desktop-r200/candidate.ps1. The auxiliary proof.exe and gate.exe use the corresponding Python generator in place of candidate.py. Quick builds of the diagnostics recompiled archive.cpp with unchanged supporting objects. Use equal.ps1 for the three-file comparator and files.ps1 for the library tree verifier.
- Keep trace.csv and archives.txt as D<number>.csv and D<number>.sha256. Save D349 meter.csv as events.csv, D356/357 layout.txt with their run numbers, and D354/358 check outputs as named. Run report.py with assertions enabled for panel validation, order checks, per-arm sums, savings, paired median reductions and wins.

The R210 PE .text digest matched 80046792b7567fe195fcb670f51dfdbc320d32fedda840a2db0db9871cc80f19. Separate builds and all six staged R219 binaries matched 3fb0b22e683646d7ac0b9558ed61d1023de6974cfbd67f45d1157221957e056a.
