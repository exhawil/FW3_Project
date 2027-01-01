# AST experiment 880 — aligned references

The encoder probes independent records before per-frame planning. A full byte comparison is required for each direct copy. For power-of-two periods from 1 KiB to 512 KiB, verify the complete record including any short tail before replacing first-frame anchor insertion with doubling copies. The literal prefix alone goes to the planner. The existing reference commands and frame format are unchanged. The scheduler keeps short literal payloads under 128 KiB with the owner. The digest consumes verified full frames in order while hot. A later mismatch leaves this digest prefix valid, because it covers the original immutable bytes. The fallback processes the ordinary frames and RecordDigest accepts only its next unprocessed address.

Experiment 878 skipped indexing too early and inflated shifted 64 KiB patterns. Experiment 879 checked the whole record before starting the digest, costing an extra cold pass. Experiment 880 interleaves the two. The shifted and edited controls ended at the original 1,092,847 and 1,097,070 bytes respectively.

## Memory comparison

Same binary, alternating old and new path after warmup. Tree encoding includes index creation. Input loading and verification are outside the timer. All trials restore and compare original bytes. Compressed record digests must agree across thread counts and trials within each mode. Columns give old → new medians in ms, with requested worker counts. A 128 MiB file has 16 independent 8 MiB records. Six pairs per synthetic case, seeded from the random fixture. Short periods below 1 KiB use a 1 KiB prefix.

| Synthetic pattern | Bytes | Encode 1 | Encode 20 | Restore 20 |
|---|---:|---:|---:|---:|
| Two alternating bytes | 468323 → 7152 | 23.82 → 11.06 | 9.38 → 5.00 | 19.61 → 17.85 |
| Random 4 KiB repeated | 343608 → 72152 | 12.66 → 10.98 | 5.51 → 5.24 | 16.78 → 17.37 |
| Lowercase 4 KiB repeated | 78166 → 46131 | 12.91 → 9.65 | 6.56 → 5.51 | 18.41 → 17.51 |
| 1 MiB random then zeros | 17243608 → 16848424 | 23.33 → 14.78 | 9.93 → 7.33 | 20.58 → 18.20 |
| Shifted 64 KiB pattern | unchanged | 12.75 → 13.14 | 5.58 → 5.80 | 16.84 → 16.71 |

The first 11 files of each fixed set had zero exact prior aligned frames among 2308 frames. Four pairs per 610 MB set, 1000 files each. Compressed record digests matched the control. Do not extrapolate synthetic gains to these inputs.

| Fixed set | Encode 1 | Encode 20 |
|---|---:|---:|
| Easy | 645.94 → 647.38 | 88.89 → 87.64 |
| Medium | 1323.31 → 1330.55 | 182.17 → 181.16 |
| Hard | 181.83 → 182.35 | 75.74 → 73.86 |
| Random | 98.49 → 97.52 | 47.59 → 49.29 |

A separate 12-pair random follow-up gave 99.18 → 99.36 ms at 1 and 48.27 → 47.97 ms at 20 (8 of 12 faster). The initial four-pair slowdown did not reproduce consistently.

All 25 CTest checks passed. Release CLI cross-decoded six cases in both directions against build 871. Corrupt reference rejection preserved a preexisting target. Release recovery and interruption checks passed. All 4000 fixed files matched SHA-256 and modification times after CLI extraction. CLI archive sizes were 52649374, 269046527, 598985778 and 610073755 bytes. Local results are under AST Bench/aligned-references-880.
