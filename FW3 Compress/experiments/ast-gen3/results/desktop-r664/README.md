# AST Gen3 R664-687. Sharing verification of linked frames

**Adopt R687 for private Gen3 resident research on R663 (33eaa96).** Apply [R687.patch](R687.patch) with [reference.py](reference.py). Keep the R650 backend. Only schedule.hpp changes. No change to the wire layout, encoder decisions, file I/O, generation sources, installed software or MSI.

## Results

NL Desktop, Core Ultra 7 265K, Windows x64, 20 workers. D651 encodes a resident input once and alternates control and candidate restoration of that same stream for eight pairs after one warmup per arm. Timing includes parsing, task construction, restore, copies, validation and synchronization. File I/O, encoding, creating pools, clearing output and independent byte comparison are outside the timer. The pack column repeats the same single observation. These are memory timings.

| D651 | R663 ms | R687 ms | Time saved | Wins |
| --- | ---: | ---: | ---: | ---: |
| Medium 610 MB | 42.492 | 39.432 | 7.20% | 7/8 |
| Driver repository | 20.411 | 17.885 | 12.38% | 8/8 |
| System libraries | 17.857 | 17.498 | 2.01% | 4/8 |
| Fonts | 11.980 | 12.294 | -2.62% | 2/8 |
| Managed | 14.884 | 14.935 | -0.35% | 3/8 |
| Silesia tar | 10.774 | 11.198 | -3.94% | 3/8 |

Individual cells are medians. Aggregates sum the arithmetic mean for each input before taking ratios. All 30 prior inputs total 6,525,659,372 original and 2,641,301,884 encoded bytes with matching source and wire fingerprints against D640. Time fell from 357.791 to 351.785 ms (1.68%, 137/240). Fourteen inputs over 80 MiB with links fell from 231.915 to 225.615 ms (2.72%, 70/112). The remaining 16 controls rose from 125.876 to 126.169 ms. The 24 outside the six development inputs fell from 239.662 to 238.497 ms (0.49%). These are reused groups, with possible overlap. Expect gains mainly for chains with costly linked frames. D658 found zero work handed off on Silesia.

* D659 reversed the starting arm. Over 12 pairs on five inputs, 103.630 to 100.098 ms (3.41%). Medium improved 7.04% (10/12) and repository 5.08% (11/12). Fonts, Silesia and libraries each won 6/12. The size of the repository gain varies.
* D656 assembled three further groups after fixing the candidate. Windows assembly DLLs, SystemResources MUN and Framework32 DLLs were sorted and deduplicated within each input by fingerprint. These 692,545,048 bytes took 42.168 vs 41.872 ms (0.70%, 16/24). Small changes here are inconclusive.
* D655 on medium, repository, libraries and managed saved 2.30% at eight workers (14/20) and 0.04% at two (9/20). D657 separately compiled R663 and R687 and swapped process order across six inputs. Four restores per arm excluding warmup saved 2.45% at 20 workers (118.241 to 115.346 ms). One worker bypasses sharing and took 1.01% longer (1131.624 to 1143.037 ms). Peak working set changes at 20 workers ranged from -8.39 to +4.58 MiB, one process per arm including input, workspace, results and both pools. The pool adds 384 atomic 32-bit indices, two counters and a flag. There is no payload buffer.

## Experiments and mechanism

* R664 D646 times the original last-arrival path. On medium the last root job in a 45.265 ms dispatch averaged 10.310 ms for its own decode and owned 51 of 56 linked frames, spending 6.245 ms on copies and 28.367 ms on hashes. Other workers were still busy during that time.
* R665-668 D647 defer verification to a second dispatch for all links or parents only, with or without opportunistic help. Deferring all without help cost 0.22%. Parent-only with help saved 3.73%. R669-674 D648 let workers claim ready parent checks after exhausting jobs or after each job, with minimum recursive depth 0, 1 or 2. Arm 5 saved 4.24% across the six inputs. R675-680 D649 changed task order by dependency distance and estimated cost. All six strategies lost 0.05-6.87%. R681-686 D650 used ready bitmaps, saving at most 2.63%. Screening results guide selection only.
* R687 lends checks on recursively completed frames with descendants. Each last arrival finishes copying before publishing a slot with release ordering. Workers try one check after each job and drain when out of jobs. Acquire reads and unique claims protect the immutable spans. A hole never blocks a worker. The barrier propagates errors before any remaining suffix is checked. A failed restore may leave private output dirty. Borrowed read-only input and disjoint unpublished output are required. No unverified output is returned as successful. Immediate verification remains for regular paths and leaves.
* D658 counted each linked verification exactly once. Over five measured runs the median maximum checks per worker fell from 45 to 6 on medium, 22 to 10 on repository. On medium the candidate still had one worker performing 51 splices, with 45 checks moving to another worker. Next investigate span copies on that path. Avoid repeatedly changing static task order.

## Checks and replay

[report.py](report.py) validates 1,906 uninstrumented harness calls including warmups and prototypes. All complete restores compare every output byte and recheck original and stream fingerprints. D646 and D658 are separate traces. D652 used guard pages, repeated references, aliases, cross-boundary and malformed spans, resealed bad digests, and recovery in the same pool at widths 1, 2, 8 and 20 (32 successes, 144 rejections). D653 used 161 frames crossing the eight-group boundary (8 successes, 32 truncations rejected). D654 reversed job order and counted failures in the helper itself (24 successes, all 18 faulty cases caught there, 771 helper calls). These checks do not cover all possible interleavings.

Run python -B report.py with the historical result directories present. For each driver run its Python generator and same-named PowerShell builder with the same fresh absolute scratch directory. Build the backend using prior.py and dll.ps1 as for R650. Copy that DLL to FW3Ast.dll and release.dll beside each executable. D646-D659 command files assume the original relative desktop corpus path and new output directories. The inventory lists staged file hashes before text normalization. All twelve regenerated reference headers matched the selected, final, guard and chain builds byte for byte. The auto driver retains an experimental on/off switch for comparison only. No benchmark inputs or executables are committed.
