# Gen3 R96–99. Preserving the 534 address stream

Control ed42e32 (Gen3 R95), Core Ultra 7 265K on NL Desktop. The
[prior address experiments](../../../ast-research/inverse.md) already
staged detection one group ahead. D144 on R81 charged 114.078 out of
1,446.744 codec worker-ms to the transform including hashing and any
copying. That old profile motivated a separate forward-only study.
The decoder, the mapped tile selector and the parser stay fixed.

## What changed

A mask bit denotes the start of a one-byte or two-byte opcode. Its
four-byte argument must be skipped even when its value is ineligible
for adjustment. A consumed opcode suppresses any apparent starts
inside its bytes and argument.

* R96 isolates the lowest set bit. Adding its intersection with the
  pair mask doubles the bit for a two-byte opcode. The resulting bit
  represents the final opcode byte. Its trailing zero count plus one
  gives the argument index. Negating the bit shifted by five makes the
  mask of remaining legal starts. A pair at 63 wraps to zero, giving a
  defined count of 64 and an empty remaining mask.
* R97 executes two slots before the variable-length loop. An exhausted
  mask selects bytes 65..68 with zero adjustment. The main loop always
  has at least 69 bytes. On the signed 25-bit domain zero adjustment is
  the identity. All other values are copied without modification.
  Transform only on private writable buffers. Lookahead reads the next
  block before any stores.
* R98 breaks a dependency between adjacent 64-byte groups. A start at
  k can invalidate at most max(0,k+6−64) bytes of the next group.
  Keep a conservative bound from the **raw** mask. Only if that bound
  overlaps a new start do we need the exact prior end. A false positive
  checks the exact end and cannot remove a legal start.
* R99 uses the highest raw start to tighten that bound. A sentinel bit
  at 58 caps the leading-zero count at five. For a remaining suffix
  shorter than 69 bytes, use the final safe 69-byte window, suppress
  positions already consumed and check the last possible single-byte
  opcode separately. Short tiles still use the scalar loop.

## Laboratory screens

[screen.cpp](screen.cpp) visits 4 MiB slices of the 610 MB medium
stream, choosing 16 KiB tiles with mode 466, minimum coverage 25 and
the 573 search policy. This is an isolated measurement before the
Gen3 regrouping and parser. The 16,571 active tiles are identical
across all methods. Copy outside timing, shift each active tile,
compare every output byte to method 0, including untouched regions.
Each screen also compares opcode-heavy generated inputs to a scalar
reference and reverses them with the existing decoder. The initial
round warms the paths. Subsequent rounds rotate by five each round
and by one per frame. Percentages are medians of paired changes in
the sums of per-frame times. Negative means faster.

| Run | Comparison | Key observations |
|---|---|---|
| [D171](masks) | 4 rounds | R96 method 1 took 40.18 vs 42.99 ms. Conditional stores in 4 and 7 cost 2.96% and 8.95%. |
| [D173](unroll) | 5 rounds | Two slots with zero adjustment saved 8.05%. Four sentinel slots with conditional value selection cost 38.46%. |
| [D174](edge) | 5 rounds | R98 method 5 took 35.70 vs 41.71 ms, faster in 5/5. Checking only the next prefix without a prior bound lost most of the benefit. |
| [D175](tail) | 5 rounds | R99 method 6 took 34.84 vs 41.65 ms. Several adjacent variants also saved 16–17%. Method 6 keeps two slots and the existing shuffle detector. |

D172 [R96](first) saved 0.429% in serial RAM packing and cost 2.162%
at 20 workers. D176 [R98](edge-reverse) saved 0.862% serial but cost
4.303% parallel. Neither was adopted. Both screens were five pairs
per worker count. The 20-worker results vary more than the serial
ones. The same packet bytes are required for all methods.

## Full comparisons against R95

D177 and D178 use the same medium input and 8 timed pairs per worker
count with each order. D183 uses the [511-EXE input](../desktop-r90/exe/sources.csv)
with the same file hashes in the same order and 6 pairs per assignment.
Each time measures compression inside preplanned groups, while input
copying, verification, file I/O and group planning are outside timing.

| RAM input | Workers | R95 ms | R99 ms | Paired time | R99 wins |
|---|---:|---:|---:|---:|---:|
| Medium | 1 | 1056.34 | 1045.35 | −1.013% | 16/16 |
| Medium | 20 | 105.47 | 104.24 | −0.579% | 9/16 |
| EXEs | 1 | 335.65 | 332.96 | −0.834% | 12/12 |
| EXEs | 20 | 36.30 | 36.05 | +0.277% | 5/12 |

[Serial thread cycle medians](ram.txt) improved on both panels.
No uniform parallel speedup. D182 [timed the integrated source](phase/summary.txt)
in isolation with and without the streaming digest. The selected
frames covered 391,896,192 input bytes. The 16,571 active tiles took
42.44 → 35.72 ms to transform and the full selected frames including
XXH3 took 59.57 → 50.35 ms. R99 won all 10 pairs in both cases.
Each digest matched the one-shot hash before transformation.
The isolated work is only part of the full engine and uses the
original 4 MiB cuts rather than the linked and compacted inputs.

D180 and D181 [file comparisons](combined.txt) include process startup
and disk I/O. Each 610 MB input is assembled from 1,000 parts before
timing. There are 8 measured pairs plus two warmup pairs per panel.
Every output archive matched R95 byte for byte, including headers.
Every extracted stream matched the original. Each set of DLL hashes
matched D130. Percentages are paired time changes.

| Input | Archive bytes | Pack | Restore |
|---|---:|---:|---:|
| Easy | 50,816,845 | +1.642% | −0.035% |
| Medium | 221,422,751 | +0.404% | −1.737% |
| Hard | 591,908,338 | −0.192% | +0.992% |
| Random | 610,003,624 | −0.701% | +0.261% |
| DLLs | 216,597,505 | −0.551% | −2.621% |

No change to restoration logic. Restore timings include the unchanged
installed library. Do not attribute those differences to the new scan.

On hard the median peak working set increased from 327.69 to 331.10
MiB, with higher readings in 8/8 pairs. [D184](location/summary.txt)
also swapped the physical locations of the two executables, repeating
hard and medium with the clean build. On hard the corresponding
medians were 329.01 and 330.13 MiB with 2/4 higher readings. The
memory difference remains unexplained. The scanner allocates no heap
memory and the lab DLL grew by 512 bytes. The file runs do not
establish an overall speed or memory improvement.

**Adopt R99 for Gen3 research** on the repeatable reduction in CPU
time for the forward filter and the 28/28 serial pack wins across
medium and executables. Parallel timing remains a separate target.
The 296 paired-driver rows across all variants include 48 earlier
trial rows and 248 for the R95/R99 comparison, including warmups and
both arms. The file runs account for 120 of those rows. No different
packet or archive was accepted. Every restored byte was compared.
[D179](checks) exercised the D168 suite with a new guarded scanner
check. For each size from 1 through 16,384 place the input next to
either inaccessible page. Also enumerate opcode pairs near group
boundaries for 14 sizes. All 79,584 forward comparisons to both
scalar and R95 output passed, as did the inverse checks. The guards
use VirtualAlloc and page protections. The separate core, ownership
and pipeline drivers retain their existing sanitizer build.

## Reproduction

* Use [build.ps1](build.ps1) with a fresh Scratch directory per trial
  and Trial 96, 97, 98, 99, guards or phase. The screen command takes
  the panel path and measured round count. Run matrix.py on the
  folder containing times.csv. The phase command takes the panel path
  and a placeholder 10. Run phase.py on that output folder. The guards
  executable takes no arguments.
* For R95 use ed42e32 and route-build.ps1, then the same arm 6
  CLI with the current route-build.ps1 for R99. Use a private directory
  for each executable and its adjacent route.dll. For intermediate R96
  or R98 substitute forward96.inc or forward98.inc in the R99 build
  script and change the call name to match.
* For RAM worker tests build the [paired driver](../desktop-r82/paired.cpp)
  without PER_ARM. Supply the installed 1.1.77 decoder, both DLL paths,
  input path, worker count, and number of pairs. Use the R90 EXE
  manifest recipe with paired82.exe. Use ram.py to merge the forward
  and reversed assignments. Driver order reverses in folders ending
  in reverse and in EXE files ending in -1. Each trial alternates
  which encoder is first.
* Use io-pairs.exe **without** --per-arm. Follow D166/D167 and use the
  same independent.ps1 input recipe. Run python ../desktop-r82/cli.py
  panels reversed. [Binary hashes](inventory.txt). D180 used an
  incremental build, D181 a clean build. Their .text sections hashed
  to 07BD70E8A864E3366A4296CC83AC0B343EC0CD7A1E1CF40234ABCCB645363347.
  No stored inputs, executables, installer changes or Silesia runs.
