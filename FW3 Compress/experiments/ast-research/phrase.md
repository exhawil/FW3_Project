# Private codec coverage and variable-length literal phrases

1725–1740. Local Core i7-12700H, x64 Windows. Four RAM classes of
610,000,000 bytes with externally framed 4 MiB packets. Totals include
the actual maps, digest, all headers and dictionaries. No archive
index or file I/O in the engine measurements. Preserve 1709 and 1722.
No remote, Silesia, competitor, shipping codec or installer changes.

## Coverage of 1709

[1725](results/1725.csv) and [1726](results/1726.csv) repeat the two
independent inventories from [Fold](fold.md) using 1709. Both restore
584 packets and compare every byte with the original. In 1725 the
separate Windows table reader counts 48,061,252 private commands.
Count each reconstructed byte once before inverse transforms.

|Input|FW3 match|FW3 literal|FW3 sparse copy|Direct|Standard coded|FW3 / input|
|---|---:|---:|---:|---:|---:|---:|
|Easy|592,544,433|14,135,103|0|73,348|3,247,116|99.46%|
|Medium|424,701,580|177,748,203|0|7,173,000|377,217|98.76%|
|Hard|0|0|13,864,852|590,920,581|5,214,567|2.27%|
|Random|0|0|0|610,000,000|0|0%|
|All|1,017,246,013|191,883,306|13,864,852|1,208,166,929|8,838,900|50.12%|

1,222,994,171 of 1,231,833,071 non-direct bytes use FW3 methods
(99.28%). Direct includes raw blocks, stored literals and sparse
gaps. In the resulting packets FW3 commands occupy 115,725,084 B
and FW3 literals, dictionaries and sparse records 159,092,341 B.
Standard coded fields take 3,106,334 B. This makes the FW3 share
98.88% of coded bytes and 18.49% of all 1,486,142,260 output bytes
after adding direct bytes and 51,572 framing bytes. Of 292 frames
with private commands only 54 have no standard coded bytes.

FW3 owns Slot search, private tokens, rank and length coding, the
two-lane tANS implementation, Wide literal coding and copy paths.
These use established LZ, Huffman and ANS ideas. The implementation
still depends on Zstd block handling, contexts, standard paths and
literal fallback. None of the shares measure novelty, source lines,
CPU cycles or attributable savings. The [release study](short.md)
measured input routed to FW3 references and search under different
rules. Do not apply the 1709 percentages to release or 1732.

## Can a literal token carry a third byte?

After matching, the 286 Wide frames have 8,730 eligible sections,
including 184,108,410 medium literal bytes with stored sections
included. Keep one token per two-byte prefix. Extend a prefix with
its most frequent successor only when that successor appears at
least three times in the sample and estimated savings clear the
pair score plus the extra byte cost. Charge two bits per observed
triple and one per pair for model error. A failed suffix consumes
a single byte so the next possible prefix remains available.

[1727](results/1727.csv) rebuilds all original dictionaries and
literal sections byte for byte. Test four thresholds, rotating by
frame. Require every reconstruction to match all literal bytes.
Delta includes one 64-bit extension mask per dictionary and one
byte per extended word. No command or outer packet changes here.

|Pair score multiplier|Easy delta B|Medium delta B|
|---|---:|---:|
|0.75|−37,951|−266,750|
|1.00|−43,904|−263,441|
|1.25|−43,059|−226,826|
|1.50|−38,880|−200,503|

Retain 1.00. [1728](results/1728.csv) compares scalar and SIMD
writers. Inspect eight overlapping prefixes, check the third byte
with 16-bit lanes and index a table with two bits per position.
Each 32-bit entry packs three alternatives for zero, one or two
bytes taken by the preceding group. Select the keep mask and next
carry, then shuffle the committed symbols. The table costs 256 KiB
once per loaded module and the worker lookup costs 128 KiB. Medium
section encode sums excluding training were 200.253 ms for pairs,
399.484 for scalar phrases and 221.373 for vector phrases.

[1729](results/1729.csv) screens all sampled triples by sorting.
Require unique prefixes and charge 2, 3 or 4 bits per occurrence.
Even the best combined result saves only 239,361 B. The two-bit
variant takes 661 ms training on medium, including the original
dictionary rebuild. Ranking words individually ignores adjacent
competing words. The screen does not isolate their overlap loss.

[1730](results/1730.csv) directs absent pair IDs to an unused
histogram row, reducing medium training from 35.601 to 28.402 ms.
Keeping just half, a quarter or an eighth of each sample saves
273,671 / 225,799 / 117,251 B combined. Use the full sample.
[1731](results/1731.csv) tests groups of 3, 4 or 5 prefix codes in
the bit writer. Five 11-bit codes and seven pending bits fit in 64.
Medium section sums are 219.757 / 207.262 / 204.369 ms, with the
original pair writer at 201.788 ms. These are single screening
passes. Choose five for integration. The integrated trailer places
the mask last to recover its length from the packet end. The screens
placed it after the 128-byte prefixes. Their byte costs are equal.

## Integrated engine

[1732](results/1732.csv) uses isolated tags 238/239. Restore all
584 frames with each engine. Verify exact agreement with every
predicted size and unchanged payloads outside Wide. Both formats
reject the other private tags. All 1,740 negative probes including
digest changes and short packets fail. 266 frames shrink, 19 grow.
[1738](results/1738.csv) compares scalar and SIMD output for all
19,683 patterns of eight candidate lengths and three incoming
overlaps. Check 512 guarded streams, equal coded bytes, exact
capacity and 1,536 required failures.

|Input|1709 B|1732 B|Delta B|
|---|---:|---:|---:|
|Easy|50,976,237|50,932,333|−43,904|
|Medium|230,312,139|230,048,698|−263,441|
|Hard|594,851,986|594,851,986|0|
|Random|610,001,898|610,001,898|0|
|Total|1,486,142,260|1,485,834,915|−307,345|

[1733](results/1733.csv) alternates order. One warmup, four single
and six 20-worker rounds per engine and affected class. Check all
7,008 restores and enforce stable packets and all frame lengths.
Times are medians in ms. Percentages are medians of paired changes,
which may differ in sign from the ratio of medians.

|Input|Workers|Operation|1709|1732|Paired change|Wins|
|---|---:|---|---:|---:|---:|---:|
|Easy|1|Encode|591.024|585.552|−0.81%|3/4|
|Easy|1|Decode|211.032|211.530|−0.25%|2/4|
|Easy|20|Encode|64.733|67.849|+2.38%|1/6|
|Easy|20|Decode|36.395|36.310|+0.62%|3/6|
|Medium|1|Encode|1484.834|1514.262|+1.49%|0/4|
|Medium|1|Decode|550.747|537.557|−2.01%|4/4|
|Medium|20|Encode|179.859|184.577|+2.29%|0/6|
|Medium|20|Decode|66.067|65.565|−0.82%|5/6|

[1739](results/1739.csv) measures separate process peak working
sets including the medium input and buffers. Single goes from
604.148 to 604.789 MiB and parallel from 882.066 to 883.598 MiB.

## Independent file checks

Run a warmup then six alternating comparisons per frame on CPU 0.
Check hashes before and after. Time columns sum per-frame medians
in ms. The first four panels were used previously. The new
[1740 manifest](results/hold1740.csv) has 41 files, 64,065,040 B,
including font collections and system binaries. No file hash matches
a prior hold manifest. Related files may still occur.

|Run / manifest|Frames|Smaller / larger|Delta B|1709 enc / dec|1732 enc / dec|
|---|---:|---:|---:|---:|---:|
|[1734](results/1734.csv) / 1524|61|54 / 7|−33,204|211.976 / 72.216|213.365 / 71.560|
|[1735](results/1735.csv) / 1700|55|47 / 8|−45,911|232.909 / 85.198|235.333 / 84.068|
|[1736](results/1736.csv) / 1607|51|42 / 6|−3,052|34.283 / 11.119|34.859 / 11.068|
|[1737](results/1737.csv) / 1717|44|36 / 8|−19,160|88.451 / 31.431|89.798 / 31.115|
|[1740](results/1740.csv) / 1740|46|36 / 10|−26,942|161.809 / 58.176|164.416 / 56.011|

Retain 1709 as the control. 1732 saves 0.109% on the two affected
RAM classes. All five panels shrink in total, and all five take
longer to encode. Preserve 1732 as a size and decode alternative.
Next test if a compact lookup can remove the extra training walk
or reuse the pair scan for groups with no extensions. Keep an exact
1732 packet check and measure parallel encode before promotion.

## Reproduction

Use [run.md](run.md) and the per-ID sources and build scripts under
AST Bench/research1075. The screens change between IDs. Preserve
their snapshots. Build br1732.cmd with WIDE_PHRASE=5. SHA-256 is
01B886F27F8908F5FC0F3E8772C0A49397D11A694DC8BD0A818612A2AF77BD7C.

* Run lab<ID>.cmd and save rank<ID>.exe stdout as results/<ID>.csv.
  1725–1731 take Baseline and 1709. 1732 adds 1732 as the last DLL.
  1738 takes no arguments. Use fold-check.py on 1726 then 1725.
  Use phrase-check.py on 1727–1732, 1738 and 1739.
* 1733 runs batch1733.exe with Baseline, 1709 and 1732. Supply
  results/1733.csv and the raw stdout path to phrase-batch.py.
  Without the second argument it validates the CSV directly.
* 1734–1737 and 1740 run hold<ID>.exe with 1709, 1732, 1732 then
  manifest paths. The second handle builds the reference packet.
  Time modes 0 and 2 only. Use phrase-panel.py on the resulting CSV.
* 1739 uses mem1739.exe with Baseline, DLL, ID and worker count.
  Append rows for 1709 and 1732 under the 1491 header, first 1
  then 20 workers. Keep the run IDs in the CSV filenames.
