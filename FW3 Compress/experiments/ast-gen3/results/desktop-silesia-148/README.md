# Silesia comparison on NL Desktop, 2027-01-01

D292, release source 1bf2746. Core Ultra 7 265K, 20 logical processors. The preflight snapshot reported 5% CPU load. This is a single pass at each worker count. Small timing differences may be noise. No tuning used the Silesia results.

| Codec | Bytes | % of input | 1 pack MB/s | 1 restore MB/s | 20 pack MB/s | 20 restore MB/s |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Gen1 | 68,389,136 | 32.27 | 567.49 | 1993.99 | 7278.47 | 20083.15 |
| Gen2 | 67,183,701 | 31.70 | 602.66 | 1954.85 | 7666.90 | 22022.35 |
| Gen3 R148 | 67,167,237 | 31.69 | 580.52 | 1914.94 | 6909.81 | 20320.17 |
| Zstd 1.6.0 level 1 | 73,301,257 | 34.58 | 710.30 | 2194.66 | 9488.59 | 22852.22 |
| Zstd 1.6.0 level 4 | 65,436,305 | 30.87 | 359.98 | 1958.66 | 2054.65 | 20097.81 |

The Gen3 stream saved 16,464 bytes over Gen2. With 20 workers Gen3 packed 9.9% slower and decoded 7.7% slower than Gen2 in this run. The size gap to level 4 is still 1,730,932 bytes. No AST generation met the [frozen target](../../../ast-research/README.md#frozen-silesia-target). The current Zstd measurements leave the frozen reference unchanged.

## Scope and checks

The same optimized lzbench executable processed silesia.tar (211,947,520 bytes) as 51 independent blocks, at most 4 MiB each. run.cmd checks the SHA-256 of both files. Affinity masks 1 and FFFFF correspond to one and twenty external workers. One codec thread per worker. A separate 50 MB file checked each adapter first. The timed speeds exclude disk I/O. All ten timed cases passed full-buffer memcmp and length checks with empty error logs. Both worker counts produced the same size per codec.

lzbench supplies all codecs with block boundaries. The sizes include each block's own codec data, including Gen1's eight-byte verification field and Gen3's packet header. They exclude any external block index and archive catalog. Gen3 uses probe, packet routing, encode and decode. The harness does not run the cross-packet scheduler, R148 whole-group placement or R143 filesystem path. These timings cannot predict installation-level extraction gains or isolate the cost of any one stage.

## Reproduction

* With the app's build dependencies populated under build/_deps, configure this directory for VS 2022 x64 in a separate build tree. Build Release targets adapt1, adapt2 and adapt3. Gen1 uses the preserved 1.1.76 codec. Gen2 uses the AstPack and AstUnpack exports of the preserved 1.1.77 build. Gen3 uses the 1.1.80 MSI engine.
* In a fresh scratch folder place the three adapters, the Gen2 and Gen3 FW3Ast.dll files renamed Gen2.dll and Gen3.dll, and run.cmd. The sibling paths in run.cmd identify the frozen external inputs. Run from there. list.txt records the transferred file hashes. The script copies each adapter in turn to fw.dll before starting a new process.
* The harness prints a fixed FW3 AST 948 label for every loaded adapter. The genN-W.csv filenames identify actual generation N and worker count W. summary.csv corrects the labels. The individual CSV files retain the original labels.
