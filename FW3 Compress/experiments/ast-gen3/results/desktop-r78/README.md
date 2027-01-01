## R78 counters on Gen3 R75

Both runs used the same medium stream on NL Desktop. Compare the
ordinary lead75.exe with the instrumented CLI using io-pairs without
--per-arm. The tool compared each restored byte with the input and
compared all archives with the uninstrumented warmup. Ten restores
per session passed. These are stage costs under load, not a speed test.

* [D134](medium/summary.txt) counted 157 jobs. Each of the 53 linked
  jobs stored multiple ranges. Together they omitted 24,296,350 bytes
  from the inner input. All 157 used Duo profile 74. The median sum of
  per-worker time from output availability to completion was 1,694.51 ms,
  including 1,522.02 ms in Duo, 37.63 ms for the original linked input
  hash, 12.36 ms to plan and shift gaps, and 9.89 ms for encoded packet
  hashes. Initial probes and writer waits precede that interval.
* [D135](deep/summary.txt) enabled ROUTE_METER and LAB_PHASE on the
  private R63 library. Of 1,507.15 summed worker-ms in Duo, the matcher
  spent 946.28, command encoding 145.05, literal compaction 199.91,
  and the mapped input transform including copy and checksum 169.65.
  Among the last jobs to complete in each group, matching consumed
  54.10 worker-ms out of 83.09 in Duo. The last job is selected by
  completion time, so its identity can vary per run.
* Each number is a median of four sums after warmup. Worker times
  overlap and include descheduling. Do not add percentiles or interpret
  the sums as wall time. Scan and emit are inside command time.
  litinner is inside lit. The other column in the deep report is the
  remaining time after subtracting the top-level measurements per job.
  For linked jobs there may be another wait after the output fence,
  before the input can be altered. The DLL hash timer measures the
  unfiltered path. Mapped inputs hash inside adjust.

Run costs.py NEW_DIR for D134 or deep.py NEW_DIR for D135. Place this
directory of scripts under results/desktop-r78 in the R75 source tree
at 3fb8619. Build the generated main with the R75 arm 6 flags. Add
/DROUTE_METER /DLAB_PHASE to the private build-duo.ps1 CL flags for
D135 only. Put its DLL beside the instrumented executable, keeping
the control in its own directory. Seed groups.csv and jobs.csv with
the corresponding first lines from this directory. Run sum.py on each
results directory. Neither the production library nor Gen2 source
was modified.
