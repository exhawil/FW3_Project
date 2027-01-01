# Encoder cost on the six-byte matcher

Local i7-12700H, memory only, independent 4 MiB frames. All times in
ms. The desktop was in use. No remote runs, Silesia refresh, change
to the production format or deployment. Only use these adapters
on trusted research inputs.

## Reproduction

Use the [1235 setup](decode-cost.md) and the builds below. In
AST Bench/research1075/ID, egID.cmd builds the DLL and labID.cmd
builds the driver. Copy the DLL as encodeID.dll. Redirect driver
stdout to results/ID.csv, then run py -B encode-cost.py results/ID.csv.
Keep 1224 and 1237 in the results directory for independent checks.
The new generators check pinned sources, write generated code in the
scratch directory and retain upstream headers. Neither generator
changes the upstream checkout.

| ID | Changes to 1235 flags | Driver after Baseline |
|---|---|---|
|1239|Remove -WalkFixed 654 -DecodeLoop 15, add -Phase|encode-parts with next573.dll next659.dll encode1239.dll|
|1240|Add -EncodeStream -1|encode-screen with next659.dll encode1240.dll 8|
|1241|Add -EncodeCodes -1|encode-screen with next659.dll encode1241.dll 8|
|1242|Add -EncodeCodes 7|decode-full with next659.dll encode1242.dll 660|
|1243|Change -WalkFixed to 0|encode-screen with next659.dll encode1243.dll 8|
|1244|Change -WalkFixed to 665|decode-full with next659.dll encode1244.dll 665|
|1245|Reuse 1244|decode-edge with next573.dll next654.dll encode1244.dll|
|1246|Reuse 1242 and 1244|encode-screen with next659.dll encode1242.dll 1 encode1244.dll|

## 1239. Where the time went

[146 medium frames](results/1239.csv). Pin CPU 0, alternate the two
matchers in a common instrumented DLL, discard one warmup and sum
per-frame medians of four passes. Each of 1,460 outputs matched its
archived packed reference and restored byte for byte through 659.
Timer 9 measures sequence code conversion here. The meter never
calls the instrumented reader, which uses the same slot. The last
three columns are parts of entropy time. Do not add their medians
to the total or interpret instrumented times as release throughput.

| Route | Matcher | Wall | Parse | Entropy | Literals | Sequence bits | Codes |
|---|---|---:|---:|---:|---:|---:|---:|
|Regular 52|573|478.091|344.984|123.175|47.321|45.963|10.551|
|Regular 52|659|477.715|344.069|123.830|47.585|46.132|10.558|
|Normalized 94|573|821.926|537.805|203.280|92.990|64.543|15.730|
|Normalized 94|659|841.153|548.737|213.417|85.334|77.862|17.877|

The normalized path accounts for the loss. Shorter matches reduce
literal work but raise both search and command costs. Table setup
fell from 2.675 to 1.108 on these frames. On all 146 frames, parse
takes 892.806 of 1318.868. Code conversion alone takes 28.435.
Eliminating that pass entirely could save only about 2.16%.

## Screening protocol

Use every fifth medium frame starting at 0, 11 regular and 19
normalized. Pin CPU 0, rotate ten paths over one warmup plus six
timed passes. Mode 0 is archived 659 and mode 1 is a native control
in the study binary. Modes 2 through 9 correspond to variants 1
through 8. Compare every packed byte and restore the raw bytes with
659 outside the timer. Each screen checks 2,100 round trips. This is
a development screen, sensitive to code layout and CPU frequency.

[1240](results/1240.csv) groups three FSE transitions and emits
length and distance fields together. Try exact and conservative
flush tests, narrow states and independent shifts. The fast paths
require scratch room or use the original loop. Variant 8 won 21/30,
276.961 vs 277.723 archived and 278.741 rebuilt. Regular frames
regressed 1.01%. A branch for zero length bits lost 2.11% overall.
Do not advance the bit writer.

[1241](results/1241.csv) tests direct 16-bit maps, smaller maps,
AVX2 conversion of eight offset codes, and counting frequencies
during conversion with two or four sets of counters. Long lengths
are corrected in both codes and counts. Variant 7, direct maps and
two counter sets, took 257.752 vs 268.944 archived and 261.767
rebuilt. Variant 4 with vector offsets took 257.861. The 2.67%
difference between controls exceeds either gain vs the rebuild.

[1242](results/1242.csv) fixes variant 7 as 660. Same 1235 protocol,
14,308 checked decodes. Four sets total 1,493,113,887 packed bytes,
identical to 659. Peak process working set 2440.48 MiB, shared by both
codecs and the harness. Medium 1-worker encode 1332.416 to 1330.743,
20-worker 166.597 to 170.487 (3/8 wins). Decode 498.176 to 496.713
and 61.833 to 62.162. The DLL grew from 1,807,872 to 1,941,504 B.
Reject 660. The screen improvement did not survive a fixed build.

[1243](results/1243.csv) specializes short literal writes. IDs 661
through 668 use bits of ID minus 653. Bit 0 selects 16 vs 8 readable
bytes, bit 1 uses aggregate assignment for short lengths and bit 2
skips copying literals on zero-literal repeat chains. The enclosing
probe ensures at least 12 readable bytes. Check 16 separately.
Long runs retain native handling. 665 won 28/30 against each control,
260.034 vs 263.694 archived and 264.378 rebuilt. 664 took 260.168.
Advance 665 alone to isolate the 8-byte copy and chain skip.

## Fixed builds and decision

[1244](results/1244.csv) repeats the 1242 protocol with 665. All four
sets again matched 659 byte for byte. Peak process working set
2440.32 MiB. The DLL stayed at 1,807,872 bytes. 14,308 verified
decodes. On medium, 665 won only 2/4 serial and 1/8 parallel encodes.
Only medium has timed encodes. The other three sets include one
untimed encode pair and six timed decode pairs each.

| Medium, median ms | 659 | 665 | Change |
|---|---:|---:|---:|
| Encode 1 |1338.265|1348.194|+0.74%|
| Decode 1 |494.895|494.339|−0.11%|
| Encode 20 |166.555|168.469|+1.15%|
| Decode 20 |61.682|61.463|−0.36%|

[1245](results/1245.csv) checks 460 guarded restores using the
[1236 protocol](decode-cost.md), 86 on normalized data. For each of
230 inputs, also encode from a guarded buffer with 665, compare
against 654 output and restore with 573. All passed, including
short buffers, truncated streams and checksum changes.

Could frame sampling explain the reversal? Compute per-frame medians
on CPU 0 in the full passes. For the 30 screened frames 660 took
0.47% more time than 659 and 665 took 0.50% more. On the other 116
frames the respective differences were −0.13% and +0.76%.
[1246](results/1246.csv) then repeats just the 30 frames with the
three fixed DLLs. Rotate through all six orders after warmup.
630 byte-checked round trips. Summed medians for modes 0/1/2
(659/660/665) were 263.125 / 262.788 / 263.888. Even reusing the
same frames immediately fails to reproduce the apparent improvements.
The measured effect depends on the build and test conditions. This
does not establish a specific instruction-cache or branch cause.

| Candidate | SHA-256 |
|---|---|
|660|99ee426c5de9b77bd3c49048956aa3eb7b1aa61d6c0a1e28620e90cc9f746d7b|
|665|f2e37bbe5b5a771cd6f2467b9a97e67dc39f0df62a30d9769fd44921b325827f|

Keep 659 and the earlier references. No new holdout spent. Require
fixed builds before considering small screen wins. Next target the
number of probes per input byte. Audit skipped positions and their
recoverable matches by miss-run length on 659 before testing a new
skip policy. Compare against the earlier skip studies and keep
only policies that also control the net cost of lost matches.
