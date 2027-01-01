# FW3 AST generation builds

| Directory | Milestone | Target |
| --- | --- | --- |
| Gen1 | 1.1.76 | fw3_ast_gen1 |
| Gen2 | 1.1.77 | fw3_ast_gen2 |
| Gen3 | R127, 1.1.78 | fw3_ast_gen3 |

The app adds only Gen3 and links its static library. Gen3 loads its own adjacent FW3Ast.dll. Both directions use this DLL. It includes the R127 state permutation, routed parser and owned-input path. The application never searches for a research DLL or another installation. The generations share pinned third-party dependencies where appropriate. The original experiments and results remain outside the shipping build.

Run the following from FW3 Compress in an x64 Visual Studio environment. Gen1 and Gen2 use independent build trees, so the preprocessor, scheduler and engine can be developed without changing the application. Gen2 and Gen3 also require PowerShell 7 and clang-cl with ld.lld.

    cmake -S AST/Gen1 -B build/gen1 -A x64
    cmake --build build/gen1 --config Release --target fw3_ast_gen1
    cmake -S AST/Gen2 -B build/gen2 -A x64
    cmake --build build/gen2 --config Release --target fw3_ast_gen2
    cmake -S . -B build -A x64
    cmake --build build --config Release --target FW3CompressMsi

## Gen3 archive

The 48-byte little-endian header contains six 64-bit fields. They are FW3AST with version 3, original byte count, catalog offset, raw and stored catalog lengths, and a checksum over header fields and stored catalog. The intervening R127 stream concatenates regular files in catalog order. It uses bounded 80 MiB groups, adaptive packet cuts, aliases, inter-packet references, and independent frame checks. File I/O can run concurrently within a group. A spanning input keeps its read handle until the final slice. Restore scatters verified ranges into the existing staged-output and conflict handling code.

The catalog stores file size (all bits set for directories), Windows modification time, attributed packet bytes, a 32-bit path length and a UTF-8 relative path with slash separators. The three leading fields are 64 bits. A shorter stored length indicates raw DEFLATE. Checksums detect corruption and provide no authentication. Gen1 and Gen2 readers are absent. Selection still decodes the full shared stream.

## Release evidence, 2027-01-01

All three Release targets built independently. On NL Desktop the CLI and DLL extracted from the 1.1.78 MSI passed list, test, full and selected extraction, empty entries, Unicode, ZIP and five rejection cases. Four 610,000,000-byte sets each restored 1,000 files with exact contents and modification times. Single end-to-end runs at 20 workers include process startup and local storage, with no throughput claims.

| Input | Archive bytes | Pack ms | Test ms | Extract ms |
| --- | ---: | ---: | ---: | ---: |
| 01-easy | 50,819,969 | 167 | 54 | 357 |
| 02-medium | 220,898,406 | 229 | 117 | 372 |
| 03-hard | 591,911,244 | 223 | 149 | 417 |
| 04-random | 610,006,766 | 214 | 145 | 395 |

Run Gen3/release-test.ps1 -Baseline <absolute path> from a fresh disposable directory with fw3.exe, FW3Ast.dll and 7z.dll. It creates a validation subdirectory. The DLL .text SHA-256 matches the verified R127 research build.

    .text  90516b2d6438104cbfcf174474ccf92946b59b361a84f47b0ea14b6f2ce2b7ee
    MSI    22ded96a9250f530e7b16928cdc33e7ec8f3ae01920912774ce572f74e5c45b1

The MSI is 3,112,960 bytes. Its 12 installed files total 7,330,596 bytes. The upgrade code is unchanged. The administrative extraction test leaves existing installations in place.
