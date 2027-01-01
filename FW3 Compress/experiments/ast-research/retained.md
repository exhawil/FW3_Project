# Which matches survived? Experiments from 1430

Local i7-12700H. Memory-only research harness, 4 MiB frames, no
production changes. Preserve 659, 757 (encode1266) and 1417. The
remote machine was in use. No new competitor or Silesia timings.

## 1430. From serialized copies back to probes

Use a private build of the pinned stock Zstd decoder. Observe each
compressed block's output pointer, literal count, and complete
serialized literal and sequence section sizes. Record every decoded
copy's output start, length, distance and preceding literal length.
Validate every source interval against the input and then the full
output against the original. Check all 146 hard frames through the
659 adapter as well. Only the 22 ordinary tag 151/175 frames have a
Zstd stream for this analysis. The other 124 use 151/139 and agree
on all lengths. Verify archived lengths against 1417 and 1427.

|22 frames|659|757|1417|
|---|---:|---:|---:|
|Packed, all overhead|88,616,758|88,533,849|88,383,515|
|Compressed blocks|408|432|442|
|Decoded copies|233,782|219,807|245,394|
|Bytes copied|4,177,399|4,199,128|4,440,944|
|Serialized literal sections|40,330,012|43,104,373|44,235,701|
|Serialized sequence sections|614,713|559,104|645,506|
|Everything else including raw blocks|47,672,033|44,870,372|43,502,308|

A compressed block can replace a raw block, so counting the literal
section alone would give the wrong sign. The 241,816 extra bytes
covered by copies cost 86,402 extra bytes of sequence data. The net
wire saving is 150,334 bytes including the change in literal coding.

Count each output byte covered by a copy in just one of the two
decodes. Distances and gap ages refer to the copy that survived.
A different source for the same covered bytes earns no credit.

|Unique coverage|757|1417|
|---|---:|---:|
|Distance 1–64|7,133|37,128|
|65–4,096|31,386|113,340|
|4,097–65,536|25,837|84,101|
|65,537–262,144|7,695|43,437|
|262,145–1 MiB|7,954|27,277|
|Over 1 MiB|3,635|20,173|
|Total|83,640|325,456|
|Preceding literals 0–63|43,571|226,851|
|64–511|4,903|77,592|
|512–4095|25,067|15,670|
|4096 or more|10,099|5,343|

Instrument 757 separately and require the identical packed bytes of
the archived DLL. Observe 7,248,468 paired slot reads (individual
slots) and 7,676,182 published positions including auxiliary puts.
These are logical operations, not hardware traffic counters. For each
copy exclusive to 1417, examine every possible aligned six-byte seed
within that copy against the 757 probe map. Assign the bytes to the
best available seed. 9,556 bytes have no six-byte seed, 168,886 have
no paired probe in the target, 73,291 have no corresponding published
source, 29,099 see different table widths, 27,633 see the same width
but a different entry, and 16,991 see the exact position. This is a
diagnostic, not a counterfactual saving. Different paths, repeat
offsets, overwritten entries, alternative sources and raw fallback
can all change the outcome.

Cross-check 1421. Starting at 757, replacing its marker after 4096
literals with a minimum costs 22,289 bytes (71). Expanding the table
then saves 51,043 (69). Keeping dense steps until 4096 saves another
119,042 (65). The command-count gate adds only 2,538 (25). Reversing
the middle two changes saves 84,537 then 85,548 (67 then 65).
The effects interact. A local search for groups of short matches
looks more promising than increasing the retention of distant keys.

## 1431. Detecting local repetition in a sparse block

All policies start with the 757 cumulative and previous literal
fraction gate. At 64 or more literals, policies 97–112 use a 16-bit
index and 113–128 repeat the experiment with a 17-bit index. Within
each group offset 0 uses 757's marker, offset 1 processes certain
misses in a separate loop, and the rest compute a 64-bit map of
candidate lanes in each tile. Bits mark bytes divisible by 64.
Try all set bits (2), force an end probe (3), expand around each
event (4–5), include matching neighbors with lags 1/4/8 (6–11)
or expand around clusters of marked symbols (12–15). Skip adjacent
nominations because every probe already publishes two keys.

Single timed pass after warmup, 146 frames, 9,928 measured and
warmup frame decodes including both controls. Use the 22 changed
frames for cycle estimates. Full fixed builds are needed for timing.

|Mode|Bytes saved vs 659|Mcycles on 22 frames|
|---|---:|---:|
|97, original marker|82,909|131.92|
|98, certain miss loop with different tail|82,893|120.70|
|99, marker map only|−133,957|129.95|
|100, force lane 63|84,109|138.31|
|106, lag 8|101,177|144.48|
|122, lag 8 with 17 bits|108,620|147.08|

The empty tile needs coverage. Simply expanding around markers did
poorly. Lag 8 helps but costs more work. The best speed lead was 98,
where the final skip of two bytes changed the output. In 129 keep the
exact original 68-byte availability check, return a possible hit
without publishing it and compute the ordinary stride on exit from
the loop. The caller still handles the initial short tail. This is
the 1432 fixed build.

## 1432–1435. Exact sequence of probes

In 1432 require byte identity with 757 across the full hard class.
Rotate 659, 757, 1432, warm up once. Nine single-worker encode medians
158.110 / 147.452 / 143.497 ms. 1432 wins only five paired trials
vs 757, with the median paired time difference −0.09%. On the 22
frames 145.368 vs 146.106 million cycles. Eighteen 20-worker medians
47.665 / 42.005 / 42.206 ms, eight wins and a +0.81% median paired
difference. Decode medians 72.630 / 71.291 / 71.683 and 42.914 /
42.835 / 42.848 ms. Peak 3,616.45 MiB for the three-way harness
including reference archives. 12,702 verified restores. Do not claim
a speed improvement from the single-pass selector experiment.

1433 compares the exact marker loop with a scalar walk against a
guard page. 798,720 cases agree in pointer and table, including
1,889,792 marker-free steps, 16,864 bucket aliases, 8,512 repeat
returns, 8,576 tag returns and 5,001,088 committed misses. 1434
tests 828 boundary and corruption cases via decode-edge. All pass.

1435 holds out 16 additional local package files, 15,418,327 bytes,
excluding hashes in prior manifests. 204 restores. 1432 and 757
are identical again, 14,363,892 bytes vs 14,248,231 for 659. The
entire regression is in the final 2,835,415-byte frame. Its packed
size rises from 2,021,255 to 2,136,916. Single worker medians are
3.112 / 3.938 / 3.666 ms respectively for 659 / 757 / 1432.
There are only four frames, insufficient for a scaling claim.
This holdout is now spent. Do not tune on it.

## 1436. Full identity check

Recheck 1432 against 757 and 659 across the four full development
sets. 14,016 verified frame restores, 3,620.58 MiB harness peak.
1432 equals 757 byte for byte on all 584 frames, 1,493,030,978
bytes vs 1,493,113,887 for 659. All the size difference is in hard.
Hard encode medians at one worker are 163.395 / 160.170 / 156.992
ms and at 20 workers 45.691 / 41.253 / 41.393 ms. 1432 beats 757
in 4/6 and 5/12 paired trials. The 22-frame cycle count increases
again (158.735 to 160.382 million at one worker). Keep 757.

## 1437. Breaking the next-position dependency

Instead of advancing from the winning lane, always advance from the
tile base. Only the selected pair depends on the current mask. Reserve
lane zero to avoid overlap across tiles. Force the last lane if no
other event qualifies. Compare 32, 40, 48 and 56-byte tiles with
the marker, the union of marker and lag-8 equality, preference for
lag-8 equality, or a five-bit lag-8 XOR test. Repeat with 16 and 18
index bits. Include 129 as control. Verified 10,220 decodes. Even
the best size (150) saved just 11,718 bytes vs 659, giving up
71,191 vs 129 and taking 154.18 vs 129.91 million cycles on 22
frames. All 32 variants used more cycles than 129. Reject this
approach. A fixed number of probes per tile loses too many groups
of neighboring matches.

## Decision

Preserve production 1064, general research 659, sparse speed 757 and
size 1417. No candidate consistently improved on the existing choices.
The next useful measurement is to partition the missed copy bytes by
the first missed seed in a run of adjacent matches. A missed lead-in
can prevent a return to dense search and hide many subsequent copies.
Measure the counterfactual benefit of one extra probe per missed run
on development data before designing a predictor. Avoid a new sweep
of tile widths and do not select on Silesia or 1435.

## Reproduction

The archived AST Bench/research1075/ID directory has source, adapter,
driver and build commands. Build and run under Temp/research1075
using the pinned optimized 948 objects. Use retained-check.py for
1430 and ridge-check.py for 1431–1437, passing results/ID.csv.

* 1430 uses eg1430.cmd (757 with Retained) and dc1430.cmd (stock
  decoder with Retained) then lab1430.cmd. Run retained with
  Baseline/03-hard, next659.dll, encode1266.dll, encode1417.dll,
  encode1430.dll and decode1430.dll. Copy retained757/fw.dll to
  encode1430.dll before running. The hooks are single-thread only.
* 1431 and 1437 use selectable Ridge 0, ridge-screen, the same
  arguments as 1421 and modes 97–128 or 129–161 respectively.
* 1432 uses fixed Ridge 129, ridge-duel with Baseline, next659.dll,
  encode1266.dll, encode1432.dll, 1432 and 1. Append the verified
  hold1435.csv paths for 1435. Select via ridge-hold.ps1.
  For 1436 use ridge-full built with RIDGE_COMPARE.
* 1433 runs pulse-guard without arguments. 1434 runs decode-edge
  with Baseline, next573.dll, next659.dll, encode1432.dll and 1432.
