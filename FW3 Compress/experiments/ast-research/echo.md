# Predicting nearby match distances

1570–1586. Research only. The control remains 1543. Same local
i7-12700H, in-memory frames up to 4 MiB, four development sets of
610,000,000 bytes. No desktop or Silesia runs, production changes
or competitor measurements. All sizes include the bytes returned
by the frame encoder. The harness provides frame lengths. This is
not an archive I/O measurement.

## What is independent?

[The input ledgers](short.md) and [the output ledger](emit.md)
have different denominators. Recounting [1383](results/1383.csv)
and [1384](results/1384.csv) gives the following breakdown. Exclude
1,114,200,294 bytes of Store input for the last column. Assign each
byte to one reference or retained search path. Count group 3 route 4
and group 0 route 0, plus group 0 routes 3 and 4 for Orbit only.

|Search implementation|FW3 reference + FW3 match search|All input|Excluding Store|
|---|---:|---:|---:|
|1064 production control|735,974,836|30.16%|55.51%|
|Orbit 570 experiment|1,305,280,033|53.50%|98.45%|

The direct command experiments here use the existing modified upstream
search and sequence store. Orbit was tested separately. No joint
coverage or speed is implied. The direct writer replaces command
coding, including recent ranks, context choices, state interleaving,
tables, extra bits and now nearby distance tokens. Its literal path
also has private coding. The surrounding frame, some literal paths,
match store and length classes still use upstream code. ANS and LZ
are established concepts. These counts cannot measure novelty,
authorship, CPU time or how much of the size reduction is ours.

|Writer|FW3 command bytes|All FW3 coded|Other coded|Direct|Framing|FW3 / coded|FW3 / output|
|---|---:|---:|---:|---:|---:|---:|---:|
|1543|116,246,607|275,338,948|3,106,334|1,208,166,929|51,572|98.88%|18.52%|
|1573|115,676,468|274,768,809|3,106,334|1,208,166,929|51,572|98.88%|18.49%|
|1581|115,922,472|275,014,813|3,106,334|1,208,166,929|51,572|98.88%|18.50%|

Verify the previous 1533 ledger against the 1543 frame sizes and tags.
For both new DLLs reconstruct the exact output from 1489 with the
standalone writer, including every unchanged field. Check each frame
delta against independently measured section sizes and update only
the private commands. Direct includes unencoded bytes inside frames.

## 1570–1572 | Frequency, history and displacement

[1570](results/1570.csv) examines 48,295,034 commands from 11,875
sections. 48,061,252 commands in easy and medium use the private
path. Hard uses the standard path even where the screen can evaluate
command variants. Random has no commands. 584 input frames checked.

|Class|Explicit distances|Seen earlier outside last three|Within eight|Within ±16 of a recent distance and at least 256|
|---|---:|---:|---:|---:|
|Easy|13,772,567|3,863,456|110,213|1,061,655|
|Medium|22,175,055|4,863,036|200,080|773,925|

The signed window is −16 through +15. [1571](results/1571.csv)
rotates 23 methods per section, including the control. Compare each
decoded triple to the original. A direct-mapped table of 32, 128 or
512 previous distances suffers collisions, index cost and model
overhead. The 32-slot variant saves only 16,121 bytes across easy and
medium. Centering on the second distance saves 375,908. Offsetting
that center by lengths does not improve it. Sharing one token across
three centers and splitting its range saves 479,034 bytes.

[1572](results/1572.csv) tests 21 methods including the control.
Keep history updates independent of the predicted rank. Separate
the predictions into symbols 23/24/25 with five bypass bits each.
The winner by bytes, mode 1605, uses a minimum distance of 256.
Exact recent hits always retain ranks 1–3. In overlapping windows
prefer B, then C, then A. The original distance determines the
next history. No ordinary symbols move. A second narrower window
around B does not earn its added cost. The token-specific bypass
width is in the decoder's transition record. Model frequencies and
all three new symbols are charged. Screening times include writing
and reading diagnostic triples, not the production sequence store.

## 1573–1586 | Full paths

1573 reserves tags 228/229. [1580](results/1580.csv) recomputes
both streams per section. An oracle that always takes the smaller
would save 341,549 bytes on easy and 235,319 on medium, only 6,729
more than using the predictor everywhere. The point of early selection
is time. Compare 32/64/128/256 prefix commands at seven thresholds.
1581 uses tags 230/231. Once per section, inspect 128 commands on a
copy of the cursor. Require at least 32 gross bypass bits saved before
paying for the extended model. Enable on 53.53% of easy commands and
20.61% of medium. For eligible counts 128–21,844 add 43,691 in
the two-byte count field to signal this choice. Keep larger counts
ordinary. Reject marked counts below the minimum. No extra bytes
or out-of-band predictor selection. Both private formats stay isolated.

|Class|1543|1573|1581|
|---|---:|---:|---:|
|Easy|51,153,642|50,813,702|50,900,447|
|Medium|230,656,257|230,426,058|230,585,317|
|Hard|594,851,986|594,851,986|594,851,986|
|Random|610,001,898|610,001,898|610,001,898|
|All|1,486,663,783|1,486,093,644|1,486,339,648|

[1574](results/1574.csv) and [1582](results/1582.csv) rotate 1489,
1543 and one candidate in separate trials. One warmup per configuration,
three timed single-worker rounds pinned to CPU 0 and six parallel
rounds across 20 workers. Each batch checks 9,636 bytewise restores.
The two readers also reject each other's private tags on all 292
applicable frames. Numbers below are the median percentage change of
paired wall times vs 1543. Positive means slower. Do not divide
unpaired medians from different runs to infer these changes.

|Class|Workers|1573 encode|1573 decode|1581 encode|1581 decode|
|---|---:|---:|---:|---:|---:|
|Easy|1|+3.32%|+7.10%|+3.31%|+3.01%|
|Easy|20|+2.84%|+0.01%|+2.13%|+0.81%|
|Medium|1|+2.86%|+3.24%|+1.26%|+2.01%|
|Medium|20|+4.26%|+1.12%|+1.41%|+1.56%|

Both candidates lose all three single-worker encoding rounds on
each set. Small parallel differences are noisy. 1581 pays the cost
of sampling in addition to regular histogram construction. It saves
324,135 bytes vs 570,139 for 1573. The 1572 screen also shows a
rise in summed diagnostic writer time from 150.00 to 189.98 ms on
easy and 282.58 to 380.98 ms on medium for mode 1605. Table reads
alone change by under 2 ms per set in this screen.

Peak process working set in MiB from one medium pass per process,
including the input buffer. [1575](results/1575.csv) gives 604.402
and 604.398 for 1543 and 1573 at one worker, 886.445 and 885.711
at 20. [1583](results/1583.csv) gives 604.402 and 604.414 for 1543
and 1581 at one worker, 886.242 and 886.375 at 20. No material
change in these runs.

[1579](results/1579.csv) tests all 4,194,304 distances for each of
six histories, including threshold, overlapping and high-distance
cases. Check cost class, payload width and inverse. The copy routine
also rejects all 96 new displacement values with no available source.
[1576](results/1576.csv) and [1584](results/1584.csv) each check 768
sections at guard boundaries, 3,834 required rejections, 6,128 mutation
probes and 171 full frames. The latter includes counts 127, 128,
21,844 and 21,845 with forced local displacements. The section flips
test memory safety, not universal corruption detection. All targeted
digest, truncation and tag tests on private frames fail closed
(393 and 384 respectively). Both full development runs restore every
frame and reject truncation and altered digests.

The fixed 52-file replay (61 frames) and two new 48-file panels
use a warmup and six rotated measurements per frame. Sum the
individual frame medians in ms. Compare candidates only to their
own 1543 controls. The fresh panels contain different files.

|Run|Input bytes|Bytes saved|Frames larger|Encode 1543 → trial|Decode 1543 → trial|
|---|---:|---:|---:|---:|---:|
|1577 replay|108,897,941|74,839|2|220.554 → 228.403|82.749 → 85.375|
|1578 fresh|61,958,292|23,499|3|131.883 → 135.737|51.008 → 52.142|
|1585 replay|108,897,941|44,556|2|222.071 → 226.814|82.368 → 84.641|
|1586 fresh|69,121,468|33,078|2|169.406 → 173.181|64.232 → 65.893|

DLLs, executables, libraries and fonts dominate the fresh panels.
Fonts account for 27,304 of the 33,078 bytes saved in 1586. These
results do not establish broad gains on other file types.

## Decision and reproduction

Keep 1543. Neither candidate clears the speed requirement. A useful
next comparison would derive the prediction directly from the
existing match search, where the distances and recent hits are
already available. Compare with the fixed 1605 token stream before
trying to widen its alphabet. The screen rules out another small
direct-mapped distance cache without stronger evidence.

Use [the previous lab setup](pulse.md) with archived sources and
br<ID>.cmd and lab<ID>.cmd under AST Bench/research1075/<ID>.
SHA-256 for 1573 is
`875A7C101E772314EA6FF334CCD4A5172EE8210C46EC595DE4F025080721443F`.
For 1581 it is
`E352E650FB8612994D20122038E4A04DF764D82A993B214BBAB07494B750F615`.

* 1570–1572 and 1580 use rank<ID>.exe with Baseline and duo1489.dll.
  1573 and 1581 append their respective candidate DLL. 1579 takes no
  arguments. Save stdout as results/<ID>.csv and verify using
  `py -B echo-check.py results/<ID>.csv`.
* 1574–1578 and 1582–1586 use the 1544–1548 batch, memory, guard and
  two-panel procedure with 1543 as the second control. The first
  control is 1489 for batch and memory and 659 for panels. Use the
  frozen hold1524.csv plus hold1578.csv or hold1586.csv respectively.
  Verify input hashes before and after timing. Use
  `py -B weave-check.py results/<ID>.csv`, appending the raw file
  path for the two batch runs. The original driver sources and
  executable for each numbered run are archived with its results.
