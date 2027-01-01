## R77 experiment, landmarks in idle packet memory

Keep R75. D132 targets the first group only. R40 added a separate
landmark pass and barrier. This [prototype](from-r75.patch) uses a
job's unused output slot before waiting for permission to encode.
A 32-bit hint holds the table index, tag and byte offset per 509-byte
stripe. A release operation publishes the hints. The scout checks
the ready bit once per lane with acquire ordering, computes missing
hints itself and releases the lane after reading. No extra dispatch
or writer overlap. Candidate matches still require byte comparisons.

[D132](medium/times.txt) changed medium pack from 196.17 to 197.62 ms,
+0.54% paired and two wins in four. The [D133 trace](trace/summary.txt)
showed a first pool interval of 26.43 vs 25.63 ms. The median of summed
pool intervals changed only from 147.48 to 147.27 ms. Internal time
through file commit increased from 171.70 to 174.23 ms. Later groups
use the same preparation as R75. I/O varies between runs. No reliable
end-to-end gain.

Apply the patch to R75 in a separate tree. Use ROUTE_FILE=6, the R75
DLL and io-pairs as in R76. D132 compares the uninstrumented builds.
D133 compares two generated with trace-pack.py. Change the candidate
label to timeline::report(77) and seed the two D112 trace CSV headers.
All twenty restores and archive comparisons passed. No ASan or expanded
panel run for this rejected prototype.

D122–133 completed 190 io-pairs restores including warmups in addition
to the D128 checks. All comparison CSVs contain ten rows and one archive
length per file. The driver compares restored bytes and archive bytes
before accepting each row. Applied patches for D124, D127 and D132
reproduced the changed source files exactly.

Next measure time spent in Duo, pre-encode validation, compaction and
packet checksums separately. The first-group search and output waits
showed limited leverage. Test both arm assignments before adoption.
