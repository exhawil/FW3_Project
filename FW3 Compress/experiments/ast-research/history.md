# Match history experiments 1149 onward

Use build-frontier.ps1 -Segments with the same optimized object files as
1147. Preserve 345's AVX2 partitioning, routing, checksum, 10-byte wrapper
and external 4 MiB frames throughout. These are research-only changes.
Raw CSVs live in results. The archived Windows executables, build commands
and sources are under AST Bench/research1075/<ID>. No Silesia tuning.

## 1149 | Attribute the history writes

Local diagnostic. Run frontier.exe <Baseline> --history and redirect to
results/1149.csv, then py -B history.py results/1149.csv. Mode 347 tracks
the last two positions in a shadow table. When an explicit distance wins,
credit the write that supplied its position before either new entry in
the pair is committed. Check the source position against the live parser.
Classify short copies as up to eight bytes. Count a substitute when the
displaced position could match the full selected length including backward
extension, respecting the window bound. This does not imply the same
distance cost, rep history, or output had the newer write been omitted.

All 35 indexed frames from 1143 passed, including 13 text frames. The
instrumented output matched 345 byte for byte and decoded exactly. Sizes
also matched 1146. Sparse frames do not use this table. A paired lookup
is counted once even if the recent distance wins. Chained repeats that
do not touch the table are excluded.

| Input | Writes | Later selected | Matched bytes | Local substitutes |
|---|---:|---:|---:|---:|
| Easy | 7,895,004 | 1,503,700 | 52,954,002 | 881,793 |
| Medium | 31,954,844 | 2,351,764 | 26,511,905 | 1,130,936 |
| Hard indexed only | 1,800,628 | 23,104 | 406,544 | 9,218 |

Groups 0/1 record the two probes on misses. 2–7 are left/right pairs
on explicit hits grouped by length up to 8, 9–16 and longer. 8–13
are analogous recent-distance hits. 14/15 are the two extra writes
after a short match and 16/17 after a longer one. On medium, 17,557,508
miss writes later supplied 631,168 explicit matches. Only 3.6% were used,
but almost none had a substitute. Group 16 replaced an identical key
90.33% of the time and 77.59% of its subsequent uses had a substitute.
The following screens test the effect of changing that history directly.

## 1150–1155 | Single-worker screens

NL Desktop Core Ultra 7 265K, affinity 1, 16 development frames of 4 MiB
each per set, easy, medium and hard. Use frontier.exe <Baseline> FLAG
redirected to results/ID.csv, then py -B matches.py results/ID.csv.
All three trials per frame and candidate decode with full byte checks.
Report sums of per-frame median times. 13,968 verified round trips
across these six screens (15 + 15 + 15 + 18 + 15 + 19 modes, each
with 48 frames × 3). The 345 control is included in each rotation.
When sizes are identical, variations in timing still include noise.
P is the left probe position, E is one past the primary match.

### 1150 | --backfill

Change only the two extra writes after a primary match when enough
bytes remain. Control writes P+2 and E−2. 348–352 keep just P+2, E−2,
E−1, E−3 or E−4. 353 drops both. 354–361 use two positions, see
backfill.hpp. The shapes of long matches in the current six- and
seven-byte indexes motivated retesting the old 1120 omissions.

| Medium | Bytes | Encode ms | Decode ms |
|---|---:|---:|---:|
| 345 | 27,005,724 | 109.571 | 37.214 |
| 348 | 27,126,295 | 108.483 | 37.419 |
| 349 | 27,112,765 | 109.427 | 37.191 |
| 353 | 27,266,055 | 108.378 | 37.594 |
| 354 | 27,074,044 | 110.303 | 37.140 |
| 357 | 27,023,479 | 110.575 | 37.611 |

Eliminating writes cost at least 107,041 bytes. Even when displaced
positions match the same length they may cost more to encode. Changing
a write can also change every subsequent probe. 354 saved 10,496 bytes
on easy, where more of the work is on text.

### 1151 | --anchors

362/363 write only the left/right entry. 364/365 pick one by a secondary
rank derived from the hash or by the lower first byte. 366–368 leave
both writes on hits but one on misses. 369/370 do the reverse.
371/372 consult only the left entry and write one or both respectively.
373 uses the rank to both read and write a single entry. 374/375 stop
writing the right slot after 16 or 32 literal bytes.

| Medium | Bytes | Encode ms | Decode ms |
|---|---:|---:|---:|
| 345 | 27,005,724 | 110.173 | 37.250 |
| 362 | 27,217,785 | 110.431 | 36.796 |
| 366 | 27,060,234 | 111.753 | 36.809 |
| 371 | 28,519,729 | 101.665 | 36.929 |
| 372 | 27,475,302 | 106.831 | 37.212 |
| 373 | 27,766,382 | 144.138 | 36.758 |
| 375 | 27,014,996 | 110.632 | 37.377 |

Cutting writes alone did not pay. The single-lookup 371 was faster
on all 16 medium frames but gave back 1,514,005 bytes. Restoring the
right write without a right read earned back 1,044,427 bytes.

### 1152 | --dense

376–386 concentrate additional writes at copy boundaries or the midpoint.
387–389 add two interior writes only after advancing 16, 32 or 64 bytes.
Inspect backfill.hpp for exact eligibility and ordering. In particular,
382 records P+2, P+3, E−4, E−3, E−2, E−1. 384 records E−4, E−2, E−1.
Candidates may write the same position twice on short matches.

| Mode | Easy bytes | Easy encode ms | Medium bytes | Medium encode ms |
|---:|---:|---:|---:|---:|
| 345 | 5,559,243 | 42.079 | 27,005,724 | 109.909 |
| 381 | 5,493,705 | 42.387 | 26,944,291 | 111.126 |
| 382 | 5,453,603 | 42.949 | 26,931,274 | 113.962 |
| 384 | 5,522,187 | 41.809 | 27,031,283 | 111.805 |
| 385 | 5,542,327 | 42.624 | 26,950,448 | 110.979 |
| 387 | 5,544,968 | 45.099 | 26,989,614 | 114.573 |

Paying for more history had better returns on easy than on medium.
The conditional interior insertions lost encode speed on both.

### 1153 | --center

Keep 384 for text. Test one five-byte probe on general input, at P or
P+1, with one or two stores and different backfill budgets. 392 is a
six-byte P+1 control. 403 advances a byte at a time. All use the 1 MiB
tagged table and verify the source. On medium, one five-byte lookup and
write at P (390) gave 27,953,641 bytes in 113.928 ms. One lookup and
both writes (393) gave 27,080,624 in 117.342 ms. Dense 403 delivered
26,761,370 in 131.325 ms. The 345 control gave 27,005,724 in 109.915 ms.
Reject the single general probe.

### 1154 | --chain

404–406 keep general parsing intact and apply 384, 382 or 381 on the
text route alone. 407–409 instead use 404 with initial recent-distance
checks at P+1, P+3 or P+4. 410–413 check P+2 again immediately following
a copy before accessing the table. Test zero writes, initial pair only,
backfill pair only or both. 414–417 repeat with P+1. 413 matched every
compressed byte of 404 and took 113.857 vs 110.375 ms on medium.
417 saved 68,715 bytes there but took 115.209 ms. Reject the new repeat
checks. 405 saved 87,632 bytes on easy with 2.29% longer encode time.
Try paying for these extra positions with smaller entries.

### 1155 | --text-index

Text previously held a 64-bit exact key representation with 16 index
bits. 418–429 store a 22-bit position and 10-bit tag in 32 bits, then
verify the full seven-byte key on a tag hit. Groups of four use 16, 17
and 18 index bits. Within each group use the 345, 384, 381 and 382
backfills respectively. 430–432 use the exact wide index with 15, 17,
18 bits and 382's writes. 418 reproduced every byte of 345. All modes
matched 345 on every non-text frame. Matched-width controls also
agreed on compressed size for 419/404, 420/406, 421/405 and 429/432.

| Easy | Bytes | Encode ms | Decode ms | Faster encode frames vs 345 |
|---|---:|---:|---:|---:|
| 345 | 5,559,243 | 42.333 | 16.365 | — |
| 418 | 5,559,243 | 41.675 | 16.277 | 13/16 |
| 419 | 5,529,343 | 41.383 | 16.286 | 15/16 |
| 420 | 5,505,759 | 41.897 | 16.373 | 9/16 |
| 421 | 5,471,611 | 42.414 | 16.241 | 6/16 |
| 425 | 5,454,263 | 42.860 | 16.323 | 5/16 |
| 429 | 5,447,757 | 44.192 | 16.311 | 1/16 |
| 432 | 5,447,757 | 45.540 | 16.263 | 2/16 |

Carry all three new 256 KiB text policies into full validation. Their
table shares storage with the 1 MiB general index. This can also save
memory on workers that process both profiles.

## 1156 | Full four-set comparison

Use -Segments. Run frontier.exe <Baseline> --history-full W with W=1,20
and masks 1,FFFFF. For each W run --peak-easy W M in fresh processes for
M=345,419,420,421 on easy, the only set containing text frames. Use
py -B full.py results/1156. As in 1147 report sums of per-set median
times from four rotations after one warmup. All 160 full-set restorations
and eight peak checks passed. Peak process working set includes test
buffers. 345 sizes match 1147. The new text count in these CSV files
comes from reclassifying input outside the timing. The encoded ID is
still 175 on both indexed routes. All 474 non-text frames per 584-frame
pass were compared to 345's packed bytes outside the timed interval.
No difference. The other 110 frames were text, all on easy.

| Mode | Total bytes | 1 encode ms | 1 decode ms | 20 encode ms | 20 decode ms | 20 peak WS MiB |
|---:|---:|---:|---:|---:|---:|---:|
| 345 | 1,502,527,396 | 1610.517 | 591.943 | 148.851 | 87.707 | 1943.254 |
| 419 | 1,502,220,590 | 1605.143 | 590.204 | 146.490 | 86.842 | 1934.613 |
| 420 | 1,502,054,145 | 1609.727 | 588.742 | 145.752 | 87.426 | 1934.715 |
| 421 | 1,501,782,784 | 1611.579 | 588.009 | 146.993 | 86.890 | 1935.602 |

| Easy only | Bytes | 1 encode ms | 1 decode ms | 20 encode ms | 20 decode ms |
|---:|---:|---:|---:|---:|---:|
| 345 | 52,034,132 | 406.486 | 162.482 | 31.641 | 19.675 |
| 419 | 51,727,326 | 399.972 | 161.139 | 30.170 | 19.314 |
| 420 | 51,560,881 | 406.321 | 161.739 | 30.113 | 19.326 |
| 421 | 51,289,520 | 409.104 | 160.623 | 30.392 | 19.082 |

Choose 420 for independent testing, giving the shortest measured
20-worker encode time on easy and saving 473,251 bytes with almost
unchanged single-worker encode time. The 20-worker peak working set
fell by 8.54 MiB on easy. Do not assign all of the aggregate time
difference to the change. The unchanged sets also fluctuate. The
shortest time across candidates does not prove a stable ranking.

## 1157 | Local source samples and boundary checks

Build -Segments -StreamGate -ShortParser 420. Use next345.dll from 1148.
The new DLL SHA-256 is
b36b22d491f42b61befb99ef3a0d363d94f8298ac7d0aa104de6af0016d2f2b6.
Build stream-check.cpp with the x64 MSVC recipe from 1138. Run locally
on the i7-12700H with affinity 1 applied after process launch. These
results are separate from the desktop measurements. Sort matching paths
and concatenate to 12, 4 and 28 MiB, respectively, cutting the last
file as needed. Each input is measured separately from memory, using
one warmup and eight alternating trials per method. Checksums included.
Full comparisons outside timing, also cross-decode the warmups and
reject changed digests. Use stream-check.exe --text next345.dll
next420.dll H J I with the following paths in order.

    %LOCALAPPDATA%\Android\Sdk\ndk\28.2.13676358\toolchains\llvm\prebuilt\windows-x86_64\sysroot\usr\include
    C:\Program Files\nodejs\node_modules
    C:\Program Files (x86)\Windows Kits\10\Include\10.0.26100.0

The original case-sensitive IDL filter found too few bytes. Retain the
first two completed samples. Include .Idl via case-insensitive matching
and run only --idl next345.dll next420.dll I. The combined foreign.csv
has one header. Use py -B text-sample.py results/1157. Treat all three
samples as spent. Distinct paths do not rule out shared content.

| Type | Files | 345 bytes | 420 bytes | 345 encode ms | 420 encode ms | 345 decode ms | 420 decode ms |
|---|---:|---:|---:|---:|---:|---:|---:|
| Android headers | 2,383 | 2,308,248 | 2,273,481 | 21.0958 | 20.8903 | 6.4781 | 6.3916 |
| JavaScript | 788 | 842,232 | 831,835 | 7.3767 | 7.2572 | 2.0038 | 2.0110 |
| IDL | 904 | 3,758,991 | 3,717,869 | 35.7657 | 35.6510 | 12.6996 | 12.4804 |

86,286 bytes smaller overall (1.25%). The sum of encode medians fell
from 64.2382 to 63.7985 ms and decode from 21.1816 to 20.8830 ms.
The small speed deltas and the slower JS decode need caution. 198
verified frame round trips. These data do not estimate Silesia performance.

Use --cutoff next345.dll next420.dll and --history-edges next345.dll
next420.dll. The former matched every packed byte on 44 synthetic
cases. The first 112 guarded cases also matched, failing the intended
coverage assertion that at least one result must change. Include 28
additional cases with changing word neighbors. The extended set has
24 different packed frames, 280 verified cross-decodes and 420 rejected
requests with truncated data, short output or altered checksum. All
cases tested input adjacent to an inaccessible page on each side in turn.

Keep 420 as a research control next to 345. Preserve production 1064
and the Silesia baselines. The main open issue is medium. A shorter
single probe was too expensive and paired miss writes had low use but
high marginal value. Next isolate the latency of verifying a source
address on a tag hit. Try separating cheap signature validation from
the data-dependent extension, with a byte-identical control. Compare
against 303/304's earlier failed XOR reuse and 1108's failed lookahead
before investing in a wider implementation.
