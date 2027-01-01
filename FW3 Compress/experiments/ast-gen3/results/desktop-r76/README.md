## R76 experiment, packet storage and writer latency

**Decision.** Keep R75. Releasing packet storage earlier helped individual
jobs. A second uninstrumented run reversed the medium result and the
additional memory was measurable. No change to the production codec or
the experimental stream.

[Trace D122](r75-trace/summary.txt) on NL Desktop. The 610 MB medium
stream used eight groups. All 222.06 MB went through sequential staging.
In the four measured runs the median sum of worker fence waits was
406.66 thread-ms. Worker pool elapsed time was 148.64 ms. This justified
revisiting R48 with a smaller allocation after the R73 ownership change.
Thread-ms overlap. They cannot be subtracted from wall time.

* D123 [fixed](fixed/times.txt) changes Packets::ahead from 4 to 12.
  All four medium pairs improved, median paired change −3.43%.
  Peak working set increased by 13.53 MiB. This also raises the slot
  budget for raw groups. Keep the result as a screening run.
* D124 [gather](gather/times.txt) uses the existing pool to concatenate
  packets into one aligned slab. Apply [this patch](gather/from-r75.patch)
  to R75. Median paired pack fell 1.94% with 24.49 MiB more memory.
  The extra dispatch and parallel copy did not justify that cost.
* D125 [reuse](reuse/times.txt) uses the [candidate](candidate.patch)
  with base always equal to peak. Reuse idle slots immediately after
  both groups. Medium won four pairs at +8.98 MiB. Random lost three.
* D126 [wide](wide/times.txt) keeps the old fallback slot positions,
  increases the candidate limit from 32 to 36 and caps spare slots at
  16. Medium won two pairs at +13.88 MiB. Random won three.
* D127 [panels](panels) and D131 [reversed](reversed) compare
  [the candidate](candidate.patch) with R75, first as arm 1, then as
  arm 0. It changes slot placement only after 8–40 MiB of packet data
  on the direct output path. The current and previous job counts set
  the number of unused slots below 32. The four-spare fallback still
  applies for large job counts. The physical allocation limit stays 52.
* [D128](checks) passed MSVC ASan core and pipeline tests including
  all 2,401 adjacent count pairs at six previous output sizes. Both
  experimental and normal CLI round trips passed. DLLs were release builds.
* [D129](select-trace/summary.txt) traced the candidate. Median aggregate
  fence wait fell to 208.45 thread-ms (−48.74%). Pool time was 144.61 ms.
  Overlapping reads instead took 90.10 vs 84.73 ms in the sum over
  groups. Internal elapsed time to commit was 170.43 vs 172.65 ms.
  Separate trace sessions cannot isolate a causal effect on wall time.
* [D130](independent) used a separately assembled 610 MB DLL stream.
  Exclude hashes in validation-files.csv and duplicate hashes within
  this panel. This does not guarantee independence from all research
  inputs. The last file is partial. Only the manifest and measurements
  are retained here.

[Combined results](combined.txt) from paired.py. Median elapsed times
and median paired changes are distinct estimates. Every archive matched
R75 byte for byte and every restore matched the original, including
warmups. D127, D130 and D131 account for 70 restores.

| Panel | Pack ms R75 → candidate | Median paired change | Wins | Peak MiB R75 → candidate |
|---|---:|---:|---:|---:|
| Easy | 107.81 → 107.30 | −0.87% | 3/4 | 229.81 → 229.76 |
| Medium | 198.25 → 198.74 | +1.38% | 3/8 | 354.10 → 362.67 |
| Hard | 171.54 → 166.81 | −2.62% | 4/4 | 328.81 → 328.12 |
| Random | 156.82 → 158.66 | +2.36% | 2/8 | 294.79 → 294.80 |
| DLL | 191.21 → 186.67 | −1.42% | 3/4 | 356.34 → 366.58 |

The random stream does not use the enlarged reserve. Do not attribute
its slowdown to extra slots. Other changes in code layout, launch order
and machine state are unresolved. Unpacking is unchanged.

Use the R75 build instructions with ROUTE_FILE=6 and the same route.dll.
Apply patches outside the repository to copies of the lab sources with
the same relative include layout. Run io-pairs without --per-arm.
For the two traces use trace-pack.py on the corresponding snapshot,
the plain R75 control, one instrumented executable, and the D112 CSV
headers. Use pack-latency.py on each result directory. D130 runs
independent.ps1 with an empty results folder containing sources.csv
initialized with file,sha256,bytes and validation-files.csv beside the
script along with lead75.exe, select76.exe, route.dll and io-pairs.exe.
For D131 the raw CSV and times.txt use candidate first. Run paired.py
to normalize arm order before aggregating.
