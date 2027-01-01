# Actual file paths and separate I/O measurements, D299 and D300

NL Desktop, Core Ultra 7 265K, Windows, local NTFS, 20 requested codec workers, normal OS caching. Each panel contains 1,000 files totalling 610,000,000 bytes. One run per distinct configuration per panel in rotating order. The sum of four runs is for four separate archives. This is a warm working-set test with process launch, file enumeration, metadata, overwrite safeguards, compression, archive publication and extraction. No explicit cache eviction or durability flush. All runs target new folders. Per-run file counts, sizes, modification times and every byte are checked separately with compare.cpp. Checks and cleanup are outside timings.

## What is comparable

* app1 and app2 use native CLI sources from c1528b4 (1.1.76) and fe3bf44 (1.1.77), rebuilt with the preserved AST generations, current common libraries and toolchain. app3 is the 1.1.80 Release CLI and adjacent DLL verified in the MSI. Measure the native engines including their own scheduling, packet grouping and archive metadata. See [runs](runs.csv).
* toggle relinks the same 1.1.80 objects with two local switches in archive.cpp. Only input file dispatch and output file dispatch become serial in serial mode. Codec concurrency, archive stream processing and transaction rules are unchanged. Parallel mode re-enables concurrent file dispatch, full mode additionally preopens eligible NTFS outputs (R143). Preopening is extraction only. Each panel's four archives including app3 must have the same SHA-256. Compression differences between parallel and full show timing variation with identical encoder logic.
* Numeric arms in runs.csv and [extra.csv](extra.csv) are an instrumented comparison using the same archive frontend, catalog, output transactions and file I/O for all five engines. Arms 1-3 are Gen1, Gen2 and Gen3 R148. Arms 4-5 use Zstd levels 1 and 4, respectively. D299 uses the app dependency 1.5.7. D300 uses the lzbench 1.6.0 source, clang-cl -O3 -march=alderlake with full LTO. The codec receives independent 4 MiB blocks, up to 20 at once. Every block has an integrity check including an 8-byte original digest for Zstd. Sizes include length tables, codec IDs, packets, checksums and catalog. All CPU phases use persistent contexts within each process. This is an experimental FW3 container, not a .zst file or a stock Zstd CLI measurement.
* Each group completes input, computation and output in sequence. src/encode/store and load/decode/dest (ms) are direct measurements at the group boundaries, not obtained by subtracting a RAM benchmark from the CLI time. src includes gathering files and store includes charging the catalog. dest includes writes, file creation and metadata. Background reservation may overlap decoding. Remaining time includes launch, command setup, catalogs, pool lifecycle, allocation, publication and shutdown. No isolated physical SSD bandwidth can be inferred. The common driver intentionally limits overlap and excludes inter-block matching, so compare the native app separately.
* R156 is a private follow-up to [R154](../desktop-r151/README.md). It selects the profile once and extends split sparse records to streaming files. D300 tests the whole CLI. It requires its own reader. No production change or MSI replacement.

## Reproduction

Start from 67d67cb with the Release build and its CMake dependencies intact. Use an absolute disposable scratch directory. Run native.ps1 twice with that directory and Gen 1 or 2. Then run common.ps1, file156.ps1 and z16.ps1. The latter takes a second argument pointing to the lzbench Zstd lib source. Native binaries are gen1/Release/native.exe and gen2/Release/native.exe, renamed native1.exe and native2.exe. Gen2.dll is gen2/generation/Release/FW3Ast.dll. Use gen1/Release/codec1.dll, the stock Release fw3.exe, FW3Ast.dll and 7z.dll. The other binaries come from the scratch root.

Each supplied D script uses a new dedicated Gen3D directory under the Transfer receiver. Stage only the files listed in inventory.txt beside the baseline folder hierarchy on the paired machine. The scripts create their own trial folder, verify and remove only their outputs, and keep results. Store D299 runs.csv here and D300 runs.csv as extra.csv. Run report.py to verify and total them. Do not open outside files with these isolated test builds.

## D299-300 results, 2027-01-01

All 56 runs produced 1,000 exact files with matching modification times each. Totals in milliseconds for 2,440,000,000 source bytes. Small differences are unresolved with these single passes.

| App | Archive bytes | Pack | Extract |
| --- | ---: | ---: | ---: |
| Gen1 | 1530748138 | 784.12 | 958.24 |
| Gen2 | 1486223734 | 806.37 | 940.02 |
| Gen3 | 1473636385 | 890.46 | 1122.26 |
| R156 experimental | 1473636101 | 903.16 | 1102.90 |

R156 saved only 284 bytes. Its hard-set restore went from 286.863 to 288.525 ms. The large apparent gain on easy is on an unchanged archive path. The block and RAM gains have not established an NTFS advantage. Keep this a separate research format.

| Gen3 dispatch | Pack | Extract |
| --- | ---: | ---: |
| One file lane, no lookahead | 889.47 | 1683.62 |
| Parallel, no lookahead | 824.67 | 1589.57 |
| Parallel with lookahead | 887.55 | 1098.49 |

Identical archives. Full versus serial restore time fell 34.75%. Early opening reduced the parallel time by 30.89%. Parallel dispatch without lookahead lost on random. The two parallel modes run the same pack path and differed by 62.88 ms, so there is no firm estimate of pack savings.

| Common path | Bytes | Pack total | Read | Encode | Store | Extract total | Load | Decode | Output |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Gen1 | 1534668899 | 1250.86 | 348.00 | 221.67 | 388.04 | 1723.44 | 240.91 | 124.63 | 1117.42 |
| Gen2 | 1483573632 | 1187.64 | 357.74 | 218.72 | 367.55 | 1864.90 | 233.49 | 104.73 | 1284.37 |
| Gen3 | 1481261602 | 1185.40 | 354.07 | 216.74 | 370.60 | 1672.39 | 232.14 | 115.22 | 1081.12 |
| Zstd 1.6.0 -1 | 1546760431 | 1214.12 | 350.19 | 198.96 | 389.76 | 1805.95 | 247.46 | 123.76 | 1200.28 |
| Zstd 1.6.0 -4 | 1487280694 | 1586.27 | 350.95 | 630.52 | 371.82 | 1700.14 | 235.07 | 127.31 | 1107.40 |

A slow output phase on the easy Gen2 run and random Zstd level 1 run distorted the overall order. Prefer the separately timed compute columns for the codec. The next useful measurement is a native comparison of the final file scatter with Gen2 on the same archive layout. Do not assign the difference between independent drivers to I/O.
