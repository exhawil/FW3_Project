# Missed runs and synchronized seeds, 1438–1444

One i7-12700H, local in-memory frames of at most 4 MiB. No changes
to production, reference DLLs or archives. The remote PC was in use.
No new competitor or Silesia measurement. See [1430](retained.md)
for actual copy coverage and [Duo](duo.md) for the separate medium
literal study. Experimental IDs are private to the harness.

## 1438. Replay with a teacher

On all 146 hard frames, run 659, 757 and 1417, read their streams
and reproduce the archived 757 output with and without observation.
Only the 22 ordinary 151/175 frames go through the copy analysis.
Decode every copy with the stock-derived reader. Verify the source
bytes independently, then compare every output byte to the input
through both the archived reader and the observer. The 124 sparse
frames contribute unchanged lengths and original decoder checks.

Form runs of consecutive 1417 copies that have at least one byte
uncovered in 757, in the same compressed block and with gaps under
64 bytes. A completely shared copy ends the run. Among 24,071 runs
5,939 have at least two copies. Of the 325,456 missing bytes, 152,509
are in the first copy of at least six bytes, 170,143 follow it, and
2,804 have no such predecessor or current seed. There are 23,637
eligible heads. Read the first six bytes of the head at source and
target to nominate positions. At a skipped mark, shorten the current
step. Do not rewind, override a committed match, visit a pair twice
or modify a stored entry directly. Marks already on the walk need
no redirect. For modes 4 and 8 also offer a local distance after a
full comparison within the window. The normal repeat decision and
match checks remain active. Measure the actual new serialized bytes,
including changed downstream parsing and raw fallback.

|Mode|Nominations|Redirects|Head bytes back|Following bytes back|Wire saving vs 757|
|---|---|---:|---:|---:|---:|
|0|None|0|0|0|0|
|1|Head target|11,224|46,709|61,088|64,786|
|2|Head source|11,218|38,350|45,577|42,426|
|3|Both|18,267|106,515|113,248|142,523|
|4|Target and distance|11,092|147,312|120,588|167,052|
|5|Last seed of head|7,553|35,121|56,445|56,062|
|6|Every eligible target|14,531|53,566|100,247|99,533|
|7|Every eligible pair of positions|21,850|108,991|145,404|168,399|
|8|All targets and distances|11,072|149,171|169,764|202,904|
|9|Target displaced by 997 modulo frame|15,192|8,141|20,641|12,939|

3 improves every affected frame, closing 94.8% of the 150,334-byte
gap. It also loses 22,317 bytes copied by 757, adds 7,676 new copy
bytes outside the teacher's coverage and increases paired reads by
559,442 slots. Changes in follow-on matches are observed jointly.
These are offline interventions, neither a deployable predictor nor
a speed claim. Hints are unnecessary to decode any stream.

## 1439–1441. Choosing the same key locally

Both sides can recognize a condition involving the same six bytes.
In the 757 sparse path after 64 literals use AVX2 to look for the
first such condition from P+4 through P+67. Check 73 readable bytes.
Fall back to P+68 if nothing fires, or use the normal step at the
tail. Keep the 16-bit active index and the preceding and cumulative
literal gate. Variants 162–177 combine the previous marker with
equality at offsets 1–5, a zero byte there, or XOR / sum modulo 128
at offsets 1, 2 and 4. 178–193 halve the background marker rate.
No distance hints or side data. 10,512 verified decodes including
controls. On the 22 frames, 97 and 129 reproduce 757 lengths at
134.17 and 126.98 million cycles. 166 saves 51,409 extra bytes at
136.48 million cycles. Select 180 for a fixed build. It uses equality
at offset three or a multiple of 128 at the key start. It saves
37,536 extra bytes at 127.72 million cycles in this single screen.

1440 checks the complete 2.44 GB inputs, including 14,016 verified
restores. Harness peak 3,620.53 MiB with three references. All
146 hard lengths agree with 1439. The other three sets are unchanged.

|Metric|659|757|1440|
|---|---:|---:|---:|
|All four sets, bytes|1,493,113,887|1,493,030,978|1,492,993,442|
|Hard bytes|594,851,986|594,769,077|594,731,541|
|Hard encode / decode ms, 1 worker|167.477 / 71.637|159.358 / 71.102|156.805 / 72.551|
|Hard encode / decode ms, 20 workers|45.815 / 42.689|42.291 / 43.464|41.828 / 43.011|

1440 wins all 6 and 12 encode pairs vs 659 but only 3 and 7 vs 757.
It improves size on this class with no reliable speed gain over 757.
1441 passes the 828 edge cases. 1443 checks all 32 marker functions
against a scalar scan next to a protected page. All 1,052,672 cases
agree, including 300,970 empty masks and 5,163 last-lane selections.

## 1442 and 1444. Independent files

1442 has 12 fresh files (11,880,868 bytes) and identical packed
lengths in three frames, 11,452,793 total. 1444 uses larger packages,
eight new files (396,397,466 bytes). Only one of 95 frames differs.
659 / 757 / 1440 totals are 394,854,053 / 394,846,032 / 394,844,734.
Single encode medians 64.269 / 59.654 / 63.622 ms, 20-worker encode
22.254 / 22.505 / 22.399. 1440 loses all six single-worker encode
pairs to 757. Only one changed frame makes attribution weak. Keep
the old controls and 1440 as a size/speed trial only. Do not train
on either manifest.

## Reproduce

Use the existing optimized 948 objects, 659 adapter and the scratch
and evidence directories in retained.md. Run lead-check.py for 1438,
ridge-check.py for 1439–1444, each with results/ID.csv. 1438 uses
eg1438.cmd and lab1438.cmd with LEAD_RUN. As in 1430 use retained
with Baseline/03-hard next659.dll encode1266.dll encode1417.dll
encode1438.dll decode1430.dll. Build 1439 with Ridge 0, modes 97,
129 and 162–193, one timed rotation. Build 1440 with Ridge 180 and
use ridge-full with RIDGE_COMPARE and the same arguments as 1436
but candidate encode1440.dll, ID 1440 and identity flag 0. For 1442
and 1444 append the verified paths from holdID.csv, selected using
ridge-hold.ps1 and its Large switch for 1444. 1441 uses decode-edge
as in 1434 with candidate 1440. 1443 runs lead-guard with no inputs.
