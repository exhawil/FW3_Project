# AST prefix dispatch and RAM measurements 844–849

On the i7-12700H, the 844 instrumented single-worker run spent 781.59 of
1323.10 ms in the fast prefix wrapper on medium and 372.25 of 635.64 ms
in the double-fast wrapper on easy. Wrappers include fallback work. With
20 workers their aggregate times were 1812.45 and 792.35 ms respectively.
These overlap and cannot be subtracted from elapsed time.

## Changes

The prefix benchmark still required the historical five-byte key and
14-bit hash. It aborted during warmup on the current six-byte profile.
Dispatch, replay and warmup now share profile checks. Reduced 13/14-bit
fast tables also participate in replay. The parallel fast benchmark now
assigns 288 independent 1 MiB jobs over the same 48 MiB sample to reduce
tail effects. The single-worker benchmark retains 48 jobs. Compare modes
within each worker count. The shipping search policy is unchanged.

## Screening decisions

845–848 used the first 16 MiB of each of six large files, so the parallel
screen has limited concurrency. Skipping zero-length literal copies,
changing table insertion order, unrolling probes and caching output
pointers gave no consistent advantage. A more aggressive step schedule
saved 3.50% single-worker time on medium but grew the output from
44,364,933 to 45,446,426 bytes. SSE2/AVX2 long-match variants on easy
did not win consistently. None was promoted.

## Full memory comparison

849 substituted only the two no-dictionary prefix functions in the same
binary. Control calls the pinned Zstd fast and double-fast implementations.
Both sides use AST preprocessing, recipes, scheduling, metadata and output.
Each set has 1,000 files and 610 MB. One warmup pair then four alternating
pairs per worker count. Time includes Tree::encode with RAM input/output.
Each run was parsed and restored outside the timer, checking all file
contents and comparing stored record digests in logical order.

| Set | Workers | Control median ms | AST median ms | Median paired time saved | AST wins |
| --- | ---: | ---: | ---: | ---: | ---: |
| Easy | 1 | 661.963 | 628.223 | 4.42% | 4/4 |
| Easy | 20 | 90.241 | 90.277 | -0.40% | 2/4 |
| Medium | 1 | 1543.915 | 1318.885 | 14.66% | 4/4 |
| Medium | 20 | 198.298 | 177.558 | 10.53% | 4/4 |

These measure the benefit of the existing AST matchers. They are not
speedups over 843. Treat parallel easy as a tie. Physical placement can
change metadata size. Independent differential replay over all 2,000
files checked 8,508 fast blocks, 4,878 compact blocks and 1,104 gap
updates with zero mismatches. All 25 CTest checks passed. The standalone
prefix_bench also completed all 128 timed rows with byte checks.
