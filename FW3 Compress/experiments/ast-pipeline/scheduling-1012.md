# AST 1001–1012 — scheduling mixed records in memory

Desktop Core Ultra 7 265K, 20 workers. The 1001 warm encoder trace
compared the 978 and 1000 prefix loops on Silesia. Record 46 of 51
(zero based) finished last in seven of eight runs. Median summed record
time divided by 20 was 22.753 vs 22.675 ms. Wall time was 28.658 vs
28.818 ms. The gap includes dispatch and synchronization. The trace
shows uneven completion in both loops and does not establish a parser
regression.

1002–1007 tried text density, neighboring byte changes, sampled word
diversity, zeros and alphabet size. Reordering all records hurt some
uniform sets. 1008 added worker creation and memory writes. The early
gain on the easy set disappeared. 1009–1012 use the full in-memory
archive path including metadata, index, frame helpers and output copies.
The benchmark joins the sorted .bin files of each set as one RAM file.
It does not time opening a thousand files or writing to disk.

## Scope

Only a single resident large file going to a memory buffer, with no
small groups, records at least 1 MiB in capacity and at least eight
tickets, more tickets than workers but fewer than four per worker.
Sample four 256-byte windows per eligible record. Require at least one
quarter of records with >=50% ASCII letters and one quarter with <12.5%.
Deprioritize low-letter samples with fewer than 48 distinct byte values.
The score is a scheduling heuristic, never a format or codec decision.
The final version computes byte diversity only after the mixed-input
gate. Index ownership is unchanged. Physical offsets can change.

## Evidence

1011 used 8 MiB records and alternating order, one warmup pair and six
measured pairs per input. Times are medians in ms. The reference uses
the same engine and skips the new scheduler. Only Silesia qualified.

| Input | Original | Candidate | Faster pairs |
|---|---:|---:|---:|
| Silesia | 32.131 | 32.125 | 5/6 |
| Easy | 40.415 | 40.817 | 2/6 |
| Medium | 77.150 | 77.584 | 3/6 |
| Hard | 54.977 | 54.775 | 2/6 |
| Random | 32.112 | 32.580 | 3/6 |

The original Silesia median is effectively unchanged. There is no
demonstrated gain on the four fixed sets. In 1012 each of the 25 full
records took a turn at the front by cyclic rotation. The partial tail
stayed last. Each arrangement had one warmup pair and one measured pair,
alternating which variant ran first. The CSV trial column is the shift.
21/25 faster, medians 33.786 vs 32.498 ms, median paired change -4.72%,
sum 863.1015 vs 810.9522 ms (-6.04%). These are related permutations
of one corpus, not independent generalization data.

Every archive was read back outside the timer. The harness checked
archive size, per-record compressed digests and restored bytes against
the input. All 25 CTest cases passed, including mixed record ordering,
queue cutoffs, equal scores, short tails and offset-to-payload checks.
Evidence under Documents/FW3 Data/FW3 Compress/AST Bench/scheduling-1012
includes 43 CSVs, diagnostic sources and the final test log.
