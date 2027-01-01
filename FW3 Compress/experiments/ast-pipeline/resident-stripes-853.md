# Splitting independent resident stripes (850–854)

For equal-sized adjacent files AST compares pieces at the same offset
and shares a record only after a full byte comparison. One worker used
to own up to eight such pieces. On the fixed sets the longest ticket
contained five different 8 MiB pieces.

For immutable resident sources with at least eight requested and budgeted
lanes, compare up to 64 bytes at the beginning and midpoint of adjacent
pieces. A difference breaks the serial dependency. Equal samples never
authorize sharing. Keep the normal memcmp, original group boundaries,
index and frame layout. File readers and single-worker runs keep the
original plan. No user setting, extra disk reads or format change.

851–852 screened splitting alone, length, sampled cost, offset and reverse
file ordering. Splitting without another sort gave the most consistent
results. 850 and 854 recorded individual ticket times in separate runs
with instrumentation. Across four post-warmup trials, the median spread
of the last ticket completion per worker fell from 18.20 to 9.94 ms on
easy and 35.53 to 12.82 ms on medium. A worker may still help with frames
after its last ticket. These are not measurements of idle CPU time.
Tickets grew from 86 to 118 and peak bytes per large ticket fell from
40 to 8 MiB in both sets.

## Independent Release binaries, i7-12700H, 20 workers

849 and 853 ast_memory_test, ABBA with a warmup per process and four
timed resident encodes per process. Medians of eight per build. Each
set has 1,000 files and 610 MB. Timing includes the archive index and
metadata. Reads, parsing, logical payload digest comparisons against
the buffered path and full byte restoration are outside the timer.

| Set | 849 ms | 853 ms | Time saved | Bytes, both |
| --- | ---: | ---: | ---: | ---: |
| Easy | 92.216 | 91.355 | 0.93% | 52,647,496 |
| Medium | 184.669 | 183.464 | 0.65% | 269,044,527 |
| Hard | 77.665 | 77.026 | 0.82% | 598,983,895 |
| Random | 53.284 | 49.157 | 7.75% | 610,072,001 |

Treat sub-1% differences as inconclusive. No inference about disk CLI
speed. All 25 tests passed, including equal samples with different
contents, true duplicates, midpoint and first-byte mismatches, one-byte
tails and rejection of short sources in ast_io_test.
