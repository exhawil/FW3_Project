# AST 240 — adaptive Huffman X2 tables

Only the MSVC x64 ISA-gated block decoder changes. The pinned sources, ordinary fallback, preprocessing, encoder, record layout and scheduling stay unchanged.

The existing weight histogram gives the number of ordered code pairs with a total length of 12 bits. Each such pair occupies one of 4096 slots under the code-tree model. Promote a capped X2 table to 12 bits only for input of at least 8192 bytes and at least 512 such pairs. This estimates the benefit without sampling input again. The table doubles from 8 to 16 KiB. Reused tables keep the original decision.

The final byte needs the first code length, even if the table entry holds two symbols. In a promoted table, varying suffix bits keeps the first symbol until a prefix bit changes. Consume exactly that prefix. The first entry distinguishes native 12-bit trees because the pinned table builder places the longest codes first. The normal 12-bit decoder checks all four input stream ends. No fast-loop bit budget was increased.

## Paired memory experiment

Build ast-engine Release with BUILD_TESTING and AST_ENGINE_BENCH on, AST_MATCH_LAB and AST_ENGINE_DIAGNOSTICS off. The literal_decode_bench target reproduces the harness for decode240.csv. Both sides use sequence decoder 233, identical fast_code frames and the same worker pool. Each pattern uses 32 one-MiB frames with uniform random symbols. After warmup the order alternates over eight rounds. Validate output outside timing. Positive percentages mean shorter median decode time.

| Symbols | 1 thread ms, 233 → 240 | Reduction | 20 threads ms, 233 → 240 | Reduction |
|---:|---:|---:|---:|---:|
|16|20.436 → 20.572|−0.66%|2.911 → 2.796|3.94%|
|32|16.836 → 16.868|−0.19%|2.826 → 2.939|−4.03%|
|48|23.081 → 17.993|22.04%|3.418 → 3.158|7.60%|
|64|30.831 → 17.999|41.62%|3.757 → 3.123|16.86%|
|80|30.748 → 25.386|17.44%|3.834 → 3.537|7.77%|
|95|31.166 → 29.593|5.05%|3.786 → 3.870|−2.20%|
|128|26.826 → 26.992|−0.62%|3.554 → 3.744|−5.33%|

235 forced X1 and lost on small alphabets. 236 always used the wider X2 table. 237 gated by estimated benefit, 239 restricted the new pairs to six plus six bits and lost the 48-symbol gain. 240 uses the histogram gate and exact last-symbol handling.

## Fixed records

One run per 610 MB set and worker count, four sets, ordinary-records-240.csv. Compare archived 233. No baseline rerun. Payload stayed at 1,529,743,035 bytes.

| Workers | Encode ms 233 → 240 | Decode ms 233 → 240 |
|---:|---:|---:|
|1|3213.262 → 3102.996|1171.486 → 1143.916|
|20|661.476 → 627.323|256.697 → 259.054|

The encoder did not change. Timing variation on unchanged paths and the single fixed run preclude assigning the aggregate differences to the decoder alone. No overall parallel win observed.

## Verification

15 CTest cases passed. Differential block tests against the pinned decoder, also run with AddressSanitizer on the modified paths, gave 8861 matching decodes, 4976 matching errors and 51 extra corruption rejections. Each additional rejection required a mutated literal-heavy frame for which the reference returned the expected size but incorrect contents. These are raw codec tests without AST integrity checks. Both Release CLIs produced identical 68,792,329-byte archives from 206 files and two directories with fixed timestamps and one encoder thread. Cross-test and cross-extract passed in both directions, comparing paths and SHA-256 digests.
