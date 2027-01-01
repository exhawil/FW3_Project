# AST 828 — unequal lengths and a second edit

Each TreeEncoder remembers one length. Offset zero resets the predecessor
at scheduler window boundaries. On a descending size step, compare the
current prefix with the start of the previous file and compare the suffix
relative to its end. A full prefix match uses tag 129. Otherwise emit up
to three tag-128 commands and at most 32 literal bytes. A gap may consume
no literals for a pure deletion. The second edit must leave a middle run
of at least 160 bytes. No third search, new file read or format change.

## RAM experiment

Same executable with unequal-length and second-edit paths toggled.
Times include tree creation of the archive and metadata encoding. Reads,
decoding and verification of every output byte occur outside timing.
12 alternating pairs after warmup, medians in ms. This is a feature
comparison and the off path still uses the new mismatch scan.

Take 10,000 bytes each from fixed files 0011, 0035, … and create 24
variants per source, 768 total. Delete 10 × global index bytes at byte
480, so adjacent lengths decrease by 10 within each group. The two-edit
case additionally sets bytes 480 and 980 to the low byte of the index.
The equal-length two-edit case only writes these two bytes.

| Generated input | 1 thread off → on | 20 requested off → on | Archive bytes off → on |
|---|---:|---:|---:|
| Easy deletion | 4.893 → 1.021 | 2.274 → 1.719 | 471273 → 92385 |
| Medium deletion | 4.562 → 1.168 | 2.335 → 1.712 | 520039 → 162484 |
| Hard deletion | 1.181 → 0.614 | 1.591 → 1.431 | 313288 → 259124 |
| Random deletion | 1.173 → 0.604 | 1.196 → 1.089 | 302456 → 259124 |
| Random deletion plus two edits | 1.294 → 0.690 | 1.271 → 1.167 | 405949 → 274537 |
| Equal length two edits | 1.402 → 0.822 | 1.256 → 1.140 | 497428 → 384026 |
| Equal length three edits | 1.366 → 1.419 | 1.336 → 1.289 | 504788 → 504788 |
| Unrelated varying lengths | 1.671 → 1.698 | 1.452 → 1.481 | 4778164 → 4778164 |

The third edit at 4200 caused a fallback and a 3.9% single-thread cost.
Only adjacent records in a common history group benefit from the new
length hint. Real project trees can sort related files far apart.

## Release 826 → 828

20 threads, five alternating CLI pairs after warmup per fixed 610 MB
set. Encoded record and metadata fingerprints identical across runs,
ignoring physical order. No consistent overall speedup.

| Set | Median ms | Archive bytes |
|---|---:|---:|
| Easy | 164.51 → 165.04 | 52649374 |
| Medium | 250.40 → 249.57 | 269046527 |
| Hard | 231.58 → 232.17 | 598985778 |
| Random | 229.03 → 229.16 | 610073755 |

826 restored all 4,000 files with SHA-256 and mtime checks. A separate
seeded 768-file set of mixed edits passed both directions (538766 →
532921 bytes). All 25 CTest cases and the Release CLI suite with forced
interruption passed. Selection exercises an empty literal frame followed
by two separated changes. See AST Bench/shifted-fields-828 for measurements.
