# NL Desktop NVMe reference

[Summary](summary.csv) reports medians of three runs per configuration.
225 runs, 75 configurations. Speeds use decimal MB/s. Ranges in the CSV
refer to total read plus write bandwidth. Drive letters are specific to
the measured machine. NTFS, logical 512 B, physical 4096 B.

| Drive | Model | Best read MB/s | Best write MB/s |
|---|---|---:|---:|
| C | Samsung 990 PRO 1 TB | 7105.5 | 6713.8 |
| D | Samsung 990 PRO 2 TB | 7133.0 | 6844.5 |
| E | XPG GAMMIX S11 Pro | 2611.0 | 2318.6 |

## Simulated archive traffic

Rates below are measured on the uncompressed side. Each row uses an
aggregate depth of eight and **1 MiB** requests. Read and write requests
are issued in a fixed ratio into separate files. No codec runs here.

| Input to output | Read 3, write 1 | Read 1, write 3 | Read 1, write 1 |
|---|---:|---:|---:|
| C to C | 5684.5 | 5251.5 | 3718.6 |
| D to D | 5949.5 | 5357.1 | 4057.2 |
| E to E | 1565.3 | 1585.2 | 1035.3 |
| C to D | 6163.6 | 6753.3 | 5966.2 |
| D to C | 5968.8 | 6700.7 | 6070.9 |

The follow-up [256 KiB run](CD-compare.csv) increased C to D 3:1 input
to 6854.3 MB/s but decreased C to C 3:1 input to 5374.4 MB/s.
Separating I/O request size from codec frame size warrants testing.
For the two 990 PRO drives a tentative 9–10 GB/s in-memory decode target
gives about 30–46% headroom over the best isolated write median.
Actual file throughput depends on overlap, memory contention, file count
and filesystem work. Keep the frozen Silesia comparison separate.

## Method and reproduction

Build [nvme.cpp](../../nvme.cpp) with MSVC x64, /O2 /std:c++20 /EHsc
/DNOMINMAX. Check drive letters and space before running. Each run creates
unique exclusive scratch files with delete-on-close in new directories on
the target volumes. Initialization writes and byte-verifies each 1 GiB
region outside timing. Windows unbuffered overlapped I/O uses one IOCP
and aligned buffers from a repeated random pool. Requests cover about
1 GiB on the larger side. Final FlushFileBuffers is timed. Device caching,
other activity and SSD temperature are uncontrolled. These are short
sequential bursts over preallocated data. Long writes after cache
exhaustion and small-file metadata costs are unmeasured.

    for %L in (C D E CD) do nvme.exe %L > %L.csv
    for %L in (C D E) do nvme.exe %L sweep > %L-sweep.csv
    nvme.exe CD compare > CD-compare.csv
    python ../../nvme_summary.py . > summary.csv

The initial comparison printed whole MiB in the two volume columns.
At 256 KiB, a 3:1 run transferred 1023.75 and 341.25 MiB. The rate
columns use the full byte counts. The summary validates both directions
against request counts and elapsed time. The writer now prints fractional
MiB too. All scratch directories were checked absent after the runs.
