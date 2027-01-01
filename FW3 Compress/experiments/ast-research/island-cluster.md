# Finding clustered repetitions in nearly incompressible frames

1976–1985. Local i7-12700H, Alder Lake tuning. Research only. Start
from the reverse mode 5 packet choices of [1959](literal-frame.md).
No Silesia, desktop, competitor, installer or archive format changes.
Resident 4 MiB frames include the original digest, tags, counts and all
decode data. The harness supplies lengths and boundaries.

## Look for what the zero-byte detector missed

[1976](results/1976.csv) verifies 146 hard frames, then indexes every
eight-byte key in the 124 sparse frames. Keep only the latest position
per 20-bit hash, compare keys and extend forward greedily within each
verbatim gap. Keep original matches and add matches of 12+ bytes.
[Rebuild and verify](island-screen.cpp) using the historical [layout
4](budget.md) and the original frame digest. This offline pass is
neither an optimum nor a timing candidate. It finds 198,100 extra
matches covering 5,588,468 bytes, including 4,211,422 at distances
under 64 KiB. Only 79,654 bytes are in new matches containing a zero
where an eight-byte key fits. 2,717,366 bytes lie in matches starting
or ending within 256 bytes of an existing reference. Categories overlap.
The 506,235,228 bytes fall to 500,277,034. Of the 5,958,194 bytes
saved, 1,269,349 come from layout 4 alone.

## Search budget

[1977–1979](island-ballot.cpp) compare ten variants per pass on the
same 124 frames. Warm up, then rotate five times on CPU 0. Compare the
original control with 1970 byte for byte. Verify every repeat against
its own initial bytes and every restore against input. Sum per-frame
median times, including the fused checksum. The zero-only detector
still handles the no-repeat shortcut. Only the second pass changes.
Each ballot examines 32 possible eight-byte keys. Require a full key
comparison before extending a match in either direction. Existing
14-bit position table with 10-bit tags, minimum length 12.

* 1977 tries displaced zero, equality at distances 1 and 4, spaces,
  lower-seven-bit zero and ASCII runs. Moving the zero alone loses
  1,020,510 bytes against layout 4. Combining both equalities with
  displaced zero saves 3,528,416 bytes vs original but adds 93% encode.
* 1978 moves signals to the start of each key and tests minimum hit
  counts, keeping or dropping single zeroes. Dense ASCII probing saves
  4,040,061 bytes at twice the encode time. Requiring three distinct
  positions with zero or equality at distance 1 or 4 saves 2,505,736
  bytes while cutting encode by 7.78%. Restore rises 2.84%.
* 1979 repeats the latter as policy 13 and tests removing the adjacent
  comparison (18), raising the threshold, restoring singleton groups,
  adding distance 2 or space, and extra probes in dense groups. Using
  policy 13 with original nine-byte records saves only 1,100,162 bytes.
  Policy 18 is fastest at 58.155 vs 71.059 ms. Its 31.879 ms restore
  is slower than 31.105 ms. Check the exact column mappings in
  [the driver](island-ballot.cpp) and [analysis](island-check.py).
  Modes 0 and 1 always mean original and layout 4 only.

## Full codec

[1981](results/1981.csv) builds [both policies](island-cluster.inc)
in one DLL with private tag 244 under RESEARCH_CLUSTER only. Keep
139 for empty streams. Default 18. No user choice. Old reader rejects
244. Verify both candidates against all original bytes. All 460
unaffected frames per candidate retain the 1959 sizes and tags. Check
non-sparse packet identity and reconcile all 124 changed lengths and
record counts per candidate against 1979. Each new private packet
must fail seven probes including the old reader, changed digest, short
data, zero or excessive count and an impossible first distance repeat.

|Policy|Hard bytes|Smaller / larger vs original|All four classes|Saving vs original|
|---|---:|---:|---:|---:|
|0|594,851,986|0 / 0|1,485,476,284|0|
|13|592,346,250|116 / 8|1,482,970,548|2,505,736|
|18|592,933,809|111 / 13|1,483,558,107|1,918,177|

[1982](results/1982.csv) tests 0, 1, 13 and 18 in the same DLL with
the same FIFO worker pool. One warmup, eight balanced rotations per
arm, 610 MB each of hard and random. Check 21,024 frame restores and
all repeated packet bytes. Hard results below show independent ms
medians and within-round median time changes. One worker pinned to
CPU 0, twenty automatically placed. Both candidates win 8/8 single
encode rounds. No reliable parallel gain. Random output stays at
610,001,898 bytes. Random paired time changes for 13 and 18 are all
within 0.62% of control.

|Workers|Operation|0 ms|13 ms|13 change|18 ms|18 change|
|---|---|---:|---:|---:|---:|---:|
|1|Encode|164.823|157.218|−4.86%|149.653|−9.57%|
|1|Restore|69.209|69.970|+1.04%|69.716|+0.52%|
|20|Encode|43.358|43.421|+0.49%|43.182|+0.29%|
|20|Restore|41.373|41.312|−1.28%|41.479|+0.79%|

[1980](results/1980.csv) and [1983](results/1983.csv) check two fresh
panels on one core, eight rotations after warmup. No exact SHA-256
duplicates with earlier hold manifests. Related files are possible.
The 24 JPG and PAK inputs (42,273,168 bytes) produce identical
packets for all policies. The 18 CAB and VSIX packages (7,410,105
bytes) change in 11 cases. Output 7,171,655 to 7,162,672 (13) or
7,165,856 (18). Sums of per-file encode medians 2.5531 to 2.5681
or 2.5458 ms. These small differences do not confirm the development
speed gain on independent inputs.

[1984](results/1984.csv) hard process peak MiB including buffers,
one sample per cell in order 0, 13, 18. Single 600.738, 600.742,
600.738. Twenty 800.590, 800.430, 800.668. [1985](results/1985.csv)
compares 65,536 masks per policy against a scalar oracle, including
exact end placement. Guarded input, output and exact-size compressed
buffers pass 192 round trips and reject 1,728 truncated packets.

Keep 18 for speed research and 13 for size. The hard set still exceeds
the archived Zstd 4 by 6,084,258 and 5,496,699 bytes respectively.
Next quantify time in the fused gap reader and check selective use of
short records against direct copy on independent larger packages.
Keep pressure on parallel wall time. Do not infer Silesia performance.

## Replay

Numeric directories under Documents/FW3 Data/FW3 Compress/AST
Bench/research1075 contain the drivers, source snapshots and DLLs.
Keep the original ledgers intact. [island-check.ps1](island-check.ps1)
checks snapshots and recomputes comparisons without retiming.

* 1976–1979 run rank<ID>.exe with Baseline and duo1970.dll.
* 1980 and 1983 use rank1980.exe with duo1981.dll then all file paths
  in hold<ID>.csv order. Verify input hashes before and after.
* 1981 uses rank1981.exe with Baseline, duo1957.dll and duo1981.dll.
* 1982 uses batch1982.exe with Baseline, duo1929.dll, duo1957.dll and
  duo1981.dll. Convert stdout with match-mix.py results/1982.csv 1982.raw.
* 1984 uses mem1984.exe with Baseline, duo1981.dll, ID 198100, 198113
  or 198118 and worker count. Append to the 1984 header at one worker
  then twenty. 1985 uses rank1985.exe with duo1981.dll.
