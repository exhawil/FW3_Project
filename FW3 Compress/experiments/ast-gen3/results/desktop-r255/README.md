# Gen3 R255-259. Predict late high-volume output

Adopt **R257 as the Gen3 research reference for mixtures of large files**. Keep R254 as the general file reference and R243 for resident input. The scope is a benchmark decision. No new runtime switch between executables is installed.

Parent 99143f9, NL Desktop, Core Ultra 7 265K, Windows NTFS and Samsung 990 PRO. The Release app, decoder, MSI and archive bytes stay unchanged. This is research into opening inputs and selecting the file writer. No codec speed or compression ratio improvement is claimed.

## What was compared

R254 predicts the whole archive from actual packet bytes in the first 80 MiB. Direct writing requires the 75% threshold, a fixed local NTFS volume with compatible sectors, at least 128 MiB of input and at least four requested workers. R219 is the earlier buffered control. R253 uses direct writing whenever eligible.

All figures use process launch through CLI exit including enumeration, validation, metadata and publication. There was no manual cache eviction or durability flush. Each arm compresses a new tree just restored by Release, then immediately compresses it again. Two rounds in each comparison reverse the arm order. Independent repetitions reverse the workload order as well. The 20 requested workers are unchanged. Each recorded first and repeat archive must compare byte for byte to the same Release archive. The restored sources are checked for bytes and file timestamps. Newly built folders have new timestamps between jobs, so the mixed jobs have per-run reference hashes. The standard 610 MB panels match the frozen Release hashes from R155.

* D424 runs both static writers. Direct output saved 4.62% on first passes and 12.48% on repeats overall. In the raw-first layout alone it took 1.37% longer initially and saved 5.30% on repeats. No universal winner.
* R255 enables the existing speculative opener on windows with fewer than eight entries if at least two files are 16 MiB or larger. D425 saved 0.33% first and lost 5.08% repeat against R254. Do not assume opening earlier is sufficient.
* R256 samples up to two 4096-byte pages per eligible pre-opened file. It rejects skewed high nibbles or frequent four-byte lag matches. D426 failed to switch in the raw-first case. The later D428 trace shows that the ZIP samples had nibble scores 15328 and 16572. The latter exceeded the 16384 cutoff although neither page had a repeated sampled word. Only 118627482 of 261597867 packed bytes were counted. D427 still saved 3.45% first and 2.46% repeat, which illustrates the noise in the elapsed times.
* R257 uses a local 1024-slot table to test aligned four-byte words for exact repetition in each sample. It abandons a file after a page with over 32 matches. Each slot stores a prior offset and every match is checked against the page. Sample sites are page-aligned near one third and two thirds. Only files at least 64 MiB in positions 1 through 15 of a speculative window qualify. Demand overrides and the existing open budget can skip samples. The first group closes the hint counter with one atomic exchange. A completed estimate of at least two full groups of low-repetition files enables direct writing even when group one compressed well. No barrier waits for a complete prediction. A demand can still wait for its own in-flight file, and a sample read failure propagates like other input failures. The hint is advisory for I/O and does not affect content or verification.
* D428 detected both packed files in raw-first order, 261597867 bytes, on both passes. D432 classified at least one 200 MB source in both easy-leading and medium-leading layouts. In D439 all four homogeneous panels retained the R254 decision. Diagnostics are separate from clean timings. D430 had no event output because the diagnostic variable was missing and is excluded from timing comparisons. D432 reran it with logging enabled.

## R257 clean comparisons with R254

Each cell below shows the change in summed time. Positive means less time. Wins count paired reductions, with four pairs per layout per pass. D429/433 use 337004744 bytes of Windows libraries concatenated in path order, their 142970385-byte ZIP and their 118627482-byte AST. D431/437 use different combinations of the four established 200000000-byte source files from the standard panels. These are new combinations of existing sources. D434/438 use the original four complete panels with 1000 files each.

| Sources in order | First | Wins | Repeat | Wins |
| --- | ---: | ---: | ---: | ---: |
| ZIP, AST | 0.45% | 2/4 | 5.84% | 3/4 |
| ZIP, AST, libraries | 9.64% | 3/4 | 9.38% | 3/4 |
| Libraries, ZIP, AST | 9.87% | 4/4 | 10.33% | 3/4 |
| Easy, hard, random | 4.65% | 2/4 | 17.10% | 4/4 |
| Hard, random, easy | -1.72% | 1/4 | -5.49% | 1/4 |
| Medium, easy, random | 10.31% | 4/4 | 7.00% | 2/4 |
| Random, medium, easy | 4.03% | 4/4 | 0.89% | 2/4 |
| Seven layouts | 6.78% | 20/28 | 6.99% | 18/28 |
| Four standard panels | 0.38% | 7/16 | -1.02% | 7/16 |

Mixed-layout totals fell from 7774.66 to 7247.43 ms on first passes and 5677.47 to 5280.35 ms on repeats. Median paired reductions were 7.53% and 10.76%. Peak process working set sampled at 5 ms rose from 362.91 to 366.30 MiB first and 361.33 to 366.15 MiB repeat. Total process CPU fell from 32.70 to 29.81 s first and rose from 30.00 to 30.58 s repeat. The standard medium repeat lost 4/4 pairs with 5.93% more time. The raw-first result alone cannot be attributed to switching writers because earlier opens and the new reads also changed.

D435 uses a single metered binary for both arms, with identical sampling. R258 disables the extra writer decision and R257 honors it. In four pairs on easy-leading and medium-leading layouts all 16 launches logged 200000000 estimated bytes and the intended switch state. First time fell from 865.58 to 850.91 ms (1.69%, 3/4), repeat from 800.21 to 741.09 ms (7.39%, 3/4). Easy-leading first passes alone took 3.01% longer. This small comparison isolates the decision within the new opener. It is separate from the clean comparisons.

## Follow-up and verification

R259 skips probes on compact windows that would exceed the open-handle quota. It also restricts new small windows to eligible initial jobs of at least 160 MiB. D442 shows zero probes across the standard panels. Against R254, D440 first passes took 5.42% longer and repeat times fell 1.33%. D441 on the four 600 MB combinations took 2.77% longer first and saved 1.87% on repeat. Two pairs per workload. Do not adopt. Fewer sample reads alone did not consistently reduce time. Timing differences on jobs with unchanged decisions are particularly susceptible to system load.

D436 verified the same R257 trial executable as D429/431/433/434/437/438. Blocking any of three large sources and injecting failure after either probe produced no published or temporary output. Terminating after 50335744 output bytes left one private file, removed on the next run. Original hashes and the restored files and timestamps matched. Archives at 1, 3, 4, 8, 20 and 32 requested workers matched Release. The separate 1240-file suite covered four blocked sources, termination, edit, replacement, deletion, resizing, timestamps, an empty folder and byte-exact recovery. The gate and fault builds exercise test conditions only.

Run python -B report.py with assertions enabled to audit 372 timing rows including diagnostics and controls. D430 remains in the row count. Use the existing Release dependencies and an empty scratch directory per builder. Build R219 and equal.exe from desktop-r212, R253 and R254 from desktop-r251 using direct.ps1 and select.ps1. Build the research executables here with few.ps1 (R255), hint.ps1 (R256), match.ps1 (R257), switch.ps1 (R258 diagnostic) and lean.ps1 (R259). D426 uses log, D428/430/432/439 use audit and D442 uses meter. D436 uses match, gate, inject and audit. The original desktop inventories identify binaries and job scripts. Text line endings in version control can differ from those of staged files. Recreate D<number>.cmd as run.cmd under a new Gen3D<number> folder next to AST948Bench1231, using an unused number in both the folder and commands. Save trace.csv, archives.txt and optional layout.txt and meters.csv as D<number>.csv, .sha256, .layout and .events. Safety logs retain their original extensions. Meter columns after panel, round, arm and pass are first raw bytes, first packet bytes, estimated low-repetition bytes and decision. Probe records instead contain probe, entry index, file bytes, page index, nibble score, lag-four matches, repeated words and whether the decision had closed at the end of sampling.

No format change or dependence on file names. The evidence is limited to a single desktop and the tested workloads. Sampling can miss a packed suffix that opens late or overestimate a structured file with two dense regions. Next isolate the effect of sample reads on first-access contention with a byte-identical no-probe control and more heterogeneous files. Keep this separate from optimizing the resident algorithm.
