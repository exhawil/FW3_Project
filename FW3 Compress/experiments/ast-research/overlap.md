# Competing match starts

## 1185 | How much can a short match hide?

Use build-frontier.ps1 -Segments and run frontier.exe Baseline --overlap
locally. Save stdout as results/1185.csv and validate with overlap.py.
Take the 22 general frames from the existing 48-frame development
screen. Of these, 14 used the regular six-byte keys and eight used
the address transform with seven-byte keys. Every instrumented 576
output must match the 573 reference byte for byte. Decode that output
and compare to the input. Sizes also agree with 1181 on the desktop.

At a direct match, look up positions +1 through +6 after the **extended**
start, strictly inside the selected match. Recover the table as it was
before writing this pair, verify both the tag and full key, skip the
current distance, extend back to the existing start at most and forward
up to 256 bytes from the probe. Lane zero picks the highest proxy score
among the six alternatives. Distance cost is floor(log2(distance+3)).
Use six bits per literal in the score. On the very next actual sequence,
credit one offset plus nine bits of command overhead if the alternate
can replace that sequence completely. Cap credit there. Count a partial
overlap separately. Zero extra offset bits for recent-distance commands.
Close any pending observation at the end of the parse block.

Run 0 means the first byte after the verified key differs. Run 1 adds
one byte, 2 extends further up to twelve bytes and 3 is longer. The
backward extension is included in matched bytes. Distances are grouped
by 4 KiB and 64 KiB. CSV field clear counts positive local scores.
Entries may overlap one another. Do not sum those bits as expected
archive savings. The estimate ignores entropy changes, table updates,
and future offset history. It is only a search diagnostic.

| Route and run | Direct hits | Later end | Positive score | Includes next command | Partial |
|---|---:|---:|---:|---:|---:|
| Regular, exact 6 |489,387|288,299|143,801|66,152|77,017|
| Filtered, exact 7 |253,593|150,210|75,057|37,648|37,615|
| Regular, all |1,438,910|666,724|330,136|160,657|202,188|
| Filtered, all |886,863|379,877|193,389|90,385|119,797|

On exact six-byte hits the first alternative alone scores positively
74,839 times. A full score evaluation slowed earlier variants 235–250.
Test decisions with an existing right slot before adding more lookups.
Probe +1 after the extended start can differ from the existing right
slot because the original match can start in either lane and extend
backward. The counts describe potential, not exact parser decisions.

## 1186 | Reuse the other slot

Run frontier.exe Baseline --conflicts on the 265K with affinity 1 and
matches.py results/1186.csv. Retain 573 routing, table size, transform,
repeat priority and decoder. When the left key hits, 577 prefers any
verified right hit. 578 requires a shorter distance, 579 a distance
below one fourth. 580 requires a mismatch after the left key. 581 adds
a shorter right distance. 582 allows either mismatch or distance under
one eighth. 583 tests the next two bytes for a mismatch and requires a
right continuation. 584 requires the left to stop at the key and the
right to continue. 585 combines the 581 conditions without short circuit.
586 and 587 look after counting the left length, on exact key length
only. 587 requires the right candidate to extend by one. 588–590 check
+2, +3 or +4 from the original probe after either lane stops at the key,
requiring that many additional bytes. These later probes see the pair
already committed. Full dictionary verification precedes each use.

All 2,160 timed round trips passed. Medium sums of 16 per-frame medians.

| Mode | Bytes | Encode ms | Decode ms | Faster encode blocks vs 573 |
|---|---:|---:|---:|---:|
|573|26,444,458|103.295|38.859|–|
|577|26,533,353|106.780|39.293|0|
|578|26,506,385|105.836|38.861|1|
|579|26,422,463|104.862|39.078|3|
|580|26,364,868|105.878|38.481|1|
|581|26,405,675|106.015|39.010|1|
|582|26,361,719|106.474|38.907|0|
|583|26,330,533|107.545|38.590|0|
|584|26,351,631|105.470|38.621|0|
|585|26,405,675|105.108|38.684|1|
|586|26,364,868|107.575|38.495|0|
|587|26,351,631|107.927|38.578|0|
|588|26,325,887|109.059|38.508|0|
|589|26,383,816|108.466|38.575|0|
|590|26,401,047|110.009|38.736|0|

Unconditional preference and preferring the closer candidate both lost
bytes. A one-byte continuation test at +1 (584) saved 92,827 bytes but
cost 2.11% on encode. The best size came from +2 (588) at 5.58% cost.
The large number of +4 merges in 1185 did not translate into similar
savings in 590. That variant probes relative to p, requires at least
four extra bytes and sees different subsequent history. Never infer
end-to-end savings from the local score.

## 1187 | Combine the key and suffix load

Run --continuation and matches.py results/1187.csv. Compare against
573 and 584. Verify the right key and the next byte with one masked
64-bit XOR. 591/592 use a packed position difference, 593/594 perform
short-circuit checks, 595/596 combine independent Boolean tests, and
597/598 check the left end after validating the right tag and bounds.
The even variants reuse the verified extra byte when extending. 599
moves the packed test before the end test. 600 uses the unsigned range
test with a separate tag. 601 discards equal distances early and 602
short-circuits only the range. 603 uses the two-byte mismatch of 583.

2,160 round trips. C++ compares 591–602 to 584 byte for byte. All
agree. In the medium screen, 573 used 103.998 ms, 584 used 106.475 ms
and 596 used 106.064 ms. 591 used 106.079 ms. The 0.015 ms difference
between the two best candidates is too small to establish a ranking.
No equivalent implementation recovered the full cost. 603 saved
113,925 bytes against 573 but cost 107.473 ms. Advance 596 alongside
584 and 588 for a larger comparison.

## 1188 | Full development comparison

Use the 265K with --overlap-full W and --peak W MODE. The command
order rotates over four measured rounds after one warmup. Check with
full.py results/1188. All 23,360 timed frame round trips and another
1,168 frames in separate peak processes passed. The full driver compares
596 to a saved 584 stream for each frame. Check the 573 sizes against
1182. With the external memory harness, frame boundaries are provided
out of band, the outer header, checksum, map and Zstd frame count
toward size. Peak working set and commit include the process buffers.

| Mode | Easy B | Medium B | Hard B | Random B | Total B |
|---|---:|---:|---:|---:|---:|
|573|51,560,881|237,087,576|594,851,986|610,001,898|1,493,502,341|
|584 / 596|51,346,313|236,207,335|594,849,920|610,001,898|1,492,405,466|
|588|51,327,852|235,996,720|594,845,283|610,001,898|1,492,171,753|

| Workers | Mode | Medium enc / dec ms | Sum of set medians enc / dec ms | Peak WS / commit MiB |
|---|---|---:|---:|---:|
|1|573|958.217 / 377.025|1533.630 / 612.694|1832.703 / 1832.914|
|1|584|987.154 / 374.878|1563.263 / 608.596|1832.691 / 1832.910|
|1|588|1016.017 / 373.842|1595.072 / 607.602|1832.699 / 1832.918|
|1|596|989.377 / 374.863|1565.422 / 608.299|1832.664 / 1832.922|
|20|573|73.099 / 30.706|143.414 / 90.973|1939.707 / 1983.027|
|20|584|75.331 / 30.571|146.340 / 91.095|1939.211 / 1982.637|
|20|588|76.202 / 30.308|146.595 / 90.562|1939.082 / 1982.777|
|20|596|75.815 / 30.894|145.791 / 91.286|1939.668 / 1983.559|

The 596 advantage over 584 on the medium screen vanished on the full
medium set. Neither won a medium encode trial against 573 at either
worker count. 588 saved 1,330,588 bytes (0.089% of compressed size)
while adding 4.01% and 2.22% to total encode time. Decode times fell
0.83% and 0.45%. Treat small time changes cautiously. The main cost
remains additional work on a high-frequency path. Peak differences
stay below 1 MiB per measurement compared with 573.

## 1189 | Separate real binaries

Use the 1188 executable on laptop CPU 0 with --overlap-check followed
by System32/mshtml.dll, mfc140ud.dll, wmp.dll and directml.dll.
target-check.py results/1189.csv validates XXH3 consistency across
rotations, frame counts and sizes. The driver also checks 596 against
584 byte for byte and every restored frame against its input. One
warmup then eight rotations gave 540 frame round trips. Preserve the
input hashes with the 1189 build records. The 1188 driver SHA-256 is
4c15c73701a1e1dc9b7aa37b76dd7be366281f00046ae86934d3d3c646000ae4.

| Mode | Bytes | Sum of file medians enc ms | Decode ms |
|---|---:|---:|---:|
|573|19,102,384|118.071|46.519|
|584|19,011,602|123.970|45.502|
|588|18,999,003|125.733|45.464|
|596|19,011,602|121.182|45.258|

Each candidate saved bytes on each file. The direction of the encode
penalty held on a different machine. Do not promote these parsers or
spend a Silesia validation on them. Keep 573 as a speed control and
588 for the size tradeoff. No change to production 1064.

## Next decision

The two adjacent probes and the later paid lookups produced too little
size reduction to justify the speed loss. Avoid another branch-order
sweep. Instead measure the repeated work across probe histories and
sequence coding independently of candidate selection. In particular,
compare the cost of explicitly coding a distance with the cost of
the resulting next two offset codes on the same recorded path. The
unconditional recent-code rewrite in 241/242 barely changed size, so
first quantify the opportunity with an offline model and stop early
if the possible gain is small. Include text, where these variants
deliberately retain 420, and retain the independent Silesia gate.
