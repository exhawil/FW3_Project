# AST Duo in FW3 Compress 1.1.77

The release uses research engine 1989 with Duo 4, kernel 4, literal 5
and cluster 18. Its private Zstd v1.6.0 source snapshot comes from the
local lzbench tree under lz+entropy/zstd, with the BSD license in
vendor/ast1989/LICENSE. Keep these sources byte intact. Generation checks
the encoder and decoder hashes. The release builds its own static CRT
DLL without the benchmark header, driver, stock object cache or test data.
The CLI loads this DLL from its own folder only when needed.

Version 2 keeps the version 1 metadata, file order and 8 MiB record index.
It allows an additional record kind 132. A record starts with this byte,
then the 64-bit XXH3 checksum of the remaining encoded bytes. Split the
original length at 4 MiB boundaries. For each part read a 32-bit packet
length and that many bytes. Zero means the next original-length part is
verbatim. A nonzero length must be smaller than the part. Short tails below
128 KiB are verbatim. Integers are little endian. Reject trailing data and
check the whole restored record against its index digest. Use the existing
tiny, uniform, duplicate and delta paths first. Retain the shared-history
encoder for small records. Write version 2 only when a worker used kind 132.

## Local verification

* Run experiments/ast-research/release-duo.cpp with the four-class Baseline,
  retained duo1989.dll and Release FW3Ast.dll. All 584 frames (2.44 GB)
  identical including checksums. Cross-decoded both ways. Rejected each
  checksum mutation and one-byte truncation.
* Run experiments/ast-pipeline/release_test.py with the Release executable
  and --duo --interrupt in a fresh scratch directory. Includes one and
  twenty workers, uneven frame boundaries, selected files, corruption,
  skipped and changed files, and interruption recovery.
* On the local i7-12700H, run tree_lab.py once per 610 MB folder with the
  installed fw3.exe, 20 workers, an empty manifest and ast-release.
  All 4,000 paths, sizes, timestamps and SHA-256 checks passed. Elapsed
  seconds include process startup and filesystem I/O. The last two
  extraction times are high. Their cause was not isolated.

|Folder|Archive bytes|Compress s|Extract s|
|---|---:|---:|---:|
|01-easy|51,653,377|0.184404|0.304676|
|02-medium|230,796,058|0.331182|0.372312|
|03-hard|593,723,301|0.397320|1.547379|
|04-random|610,058,294|0.303473|8.977360|

The installed CLI accepted archives from 1.1.76 and 1.1.77. The old
CLI rejected the new version 2 sample. The pre-v3 CPU path was not
tested on physical hardware.
