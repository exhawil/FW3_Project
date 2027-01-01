# Recovering displaced matches on normalized address data

Local i7-12700H, independent frames up to 4 MiB, existing 659 reader,
checksum and wrapper. No change to the production release, desktop
measurements or Silesia. Development medium set only. All exact
commands, binaries and snapshots are in AST Bench/research1075/ID.
Build like 1235 with -WalkFixed 762 for 1273 or 0 for the rotating
screens. Pass Baseline next659.dll encodeID.dll to the indicated
driver, then any additional arguments below. Save stdout under
results/ID.csv and run py -B reuse-check.py results/ID.csv.

## 1273 | Which losses can a larger index recover?

[Audit](results/1273.csv) with [reuse-audit.cpp](reuse-audit.cpp).
Shadow 659's 17-bit buckets at exactly the same positions including
both backfills. Compare both entries before committing the two writes.
Verify the original position and full six-byte equality at every pair.
All 94 normalized frames matched the reference compressed bytes and
restored input. 2,990 blocks, 54,920,417 pairs, 5,319,036 recent-offset
wins, 14,372,370 ordinary hits and 35,229,011 misses.

| Alternative | Added pairs | Lost pairs | Additional offers after clipping |
|---|---:|---:|---:|
|18-bit direct|1,244,476|0|660,660|
|19-bit direct|2,336,830|0|1,313,050|
|17-bit plus previous distinct key|1,650,382|0|835,337|
|Protect a reused key once|587,935|407,989|266,932|

A pair counts if either position matches. Retention need not reproduce
the same offset. Choose the longer offer including backward extension
then clip at the next selected match or block end. Require six bytes
and a positive proxy value at six bits per literal versus eight plus
the bit width of distance + 3. Offers overlap and do not measure actual
savings. For the previous distinct key, 488,722 of the 835,337 clipped
offers came from keys which had not just repeated and had only one
intervening write. Prioritizing recent hits cannot recover these.

## 1274 | One-use credit inside the existing slot

[Screen](results/1274.csv) with gap-screen 763 12. CPU 0, every fifth
medium frame that uses normalization (19 total), one warmup, five
rotations. Sum frame medians in ms. Check 1,596 restores against
every input byte, including both controls. The top bit carries the
credit. Eight tag bits and the presence flag remain. Full matches
still require a source check. 763 approximates the audit's reuse
decision with tag equality, 764–767 restrict protection to different
insertion sites. 768 drops the credit even for repeated keys.
769–772 issue credit by site. 773 keeps an older position on tag
equality. 774 always issues credit and consumes it on the next write.

| ID | Bytes vs 659 | Encode | Decode |
|---|---:|---:|---:|
|659|0|171.934|66.491|
|654 in build|0|173.519|65.990|
|763|+27,233|198.093|67.208|
|764|+5,208|190.142|66.513|
|774|+687,225|184.926|66.665|

All twelve increased size and lost every encode comparison. Even the
cheapest policy adds a read dependency to writes. Reject all twelve.

## 1275 | Capacity, footprint and storage width

[Screen](results/1275.csv) with gap-screen 775 12. Same rotation and
1,596 verified restores. Each row compares four-byte slots, three-byte
slots written with a 16-bit and an 8-bit store, and three-byte slots
written with a masked read-modify-write preserving the neighbor. Use
a final guard byte for the unaligned 32-bit access. Both reads precede
both writes, but the masked store rereads the neighboring byte when
updating, including aliases. Retain a one-based position in 22 bits.
Zero positions cannot match. Only two fingerprint bits remain.
Scale an 18-bit index by 2/3 or 3/4 for the two intermediate rows.
At most two consecutive buckets merge. The resulting range of the
48-bit product is narrower than 2^32. Equal low input words force
equal low product words, hence equal full products, and the odd
multiplier is invertible. The normal 32-bit verification suffices.

| IDs | Slots | KiB payload 4 / 3 | Bytes vs 659 | Encode 4 / split / masked |
|---|---:|---:|---:|---:|
|775–777|131,072|512 / 384|0|169.879 / 244.817 / 248.213|
|778–780|174,763|682.7 / 512.0|−260,732|180.936 / 268.939 / 275.521|
|781–783|196,608|768 / 576|−333,775|179.052 / 259.641 / 265.940|
|784–786|262,144|1024 / 768|−495,004|181.052 / 264.160 / 268.339|

Check byte identity within each row, including the original 659 for
the first row. Frozen 659 took 173.866 ms and the in-build equivalent
654 took 170.636 ms. Do not treat the first row's control difference
as a gain. All larger tables reduced size on all 19 frames. The two
three-byte implementations were much slower. Both reduce tag quality
and change the memory operations, so this does not isolate either
cost. Payload counts exclude padding, vector capacity left from other
frames and the rest of the process.

## 1276 | Spend less work inside literal runs

[Screen](results/1276.csv) with gap-screen 787 12. Repeat 1,596 checks.
Use the new six-byte matcher with 768 KiB (787–792) or 1 MiB
(793–798). Unlike 1180 this trades the space gained from a larger
six-byte index against less frequent probing. After a miss step by
three plus the literal run divided by 16, 32 or 64, then test
division by 32 with biases of 20 or 26, then four plus run / 128.

| ID | Bytes vs 659 | Encode | Decode |
|---|---:|---:|---:|
|659|0|172.089|65.584|
|654 in build|0|173.574|65.918|
|788|−151,388|178.021|66.517|
|792|+464,803|172.285|66.975|
|794|−324,678|178.310|66.640|
|795|−467,131|182.001|66.170|

None simultaneously cut size and encode time. Test the same /32
growth for both capacities on the complete medium input and compare
to the default /128 on 768 KiB. Retain both controls.

## 1277 | Full medium results

[Run](results/1277.csv) with [reuse-full.cpp](reuse-full.cpp),
encode1276.dll 788 794. Queue the 146 frames in input order from
memory. Rotate all five modes with one warmup, ten measured trials
at 20 workers and five on CPU 0. Reverse the rotation in the second
half of the parallel test. Install the thread-local selector outside
timing. Include transformations, checksum, wrapper and entropy coding.
Check every restoration and require byte identity between controls
and on all 52 non-normalized frames. Cross-read final streams with
archived 659. Check sizes against 1275 and 1276 where available.

| ID | Bytes | Encode ms 1 / 20 | Decode ms 1 / 20 |
|---|---:|---:|---:|
|659|236,699,122|1430.191 / 183.184|524.957 / 65.067|
|654 in build|236,699,122|1453.850 / 181.149|531.375 / 64.526|
|781|234,437,488|1466.276 / 193.464|528.517 / 65.446|
|788|235,405,878|1487.826 / 194.227|532.781 / 66.116|
|794|234,348,917|1494.906 / 215.008|532.804 / 66.883|

12,410 frame round trips. Peak working set 3,171.7 MiB for the
entire five-way harness with reference copies. This is not the
peak for one codec. 781 reduced size in all 94 normalized frames
with a median saving of 15,202 bytes. The top ten account for 41.1%
of savings. Encode time rose 2.52% and 5.61% vs 659 with one win
at each width. On normalized frames, the sum of per-frame median
encode cycles increased 5.67% and 10.77% respectively. Even unchanged
frames varied by −2.44% and +2.25%. Do not infer hardware cache misses
from these counts. 788 failed to recover the speed and saved less.
794 saved just 88,571 more bytes than 781 while increasing parallel
encode time to 215 ms. Reject all three as defaults.

### Can an early sample locate the savings?

Use the 1273 direct 18-bit shadow's sum of clipped offer lengths
as an offline proxy for 781's per-frame savings. Pearson correlations
on the 94 frames are 0.138, 0.227 and 0.322 using only the first
one, two and four blocks. Taking every eighth block from zero
(typically four samples) gives 0.534. Taking every fourth gives
0.686. Full-frame correlation is 0.912. This is exploratory and the
overlapping offers are not predicted byte savings. The shadow sees
all previous writes even for the distributed samples. It is too
costly to run as a first pass and it observes future input.

## 1278 | Boundary checks and decision

[Checks](results/1278.csv). Run decode-edge with Baseline next573.dll
next659.dll encode1276.dll 781. Install the selector on the calling
thread before creating contexts. 46 lengths across seven patterns
and two writers give 644 streams. Read every stream with the two
archived decoders and the study decoder. Check deterministic output,
guarded ends, modified checksum, short output buffer and truncated
input. All passed. 35 changed lengths, all on normalized real data.

Preserve 659 as the reference and 757 for sparse work. Do not retune
on Silesia or spend a fresh holdout on candidates which failed the
development speed test. Next test a low-cost sample of displaced
keys across the walk against 1273, with a separate test of whether
prior blocks predict the next one. Any decision must pay its own
cost and avoid resetting history. Avoid another full size sweep.
