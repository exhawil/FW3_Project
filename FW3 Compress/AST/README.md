# FW3 AST generation builds

| Directory | Milestone | Target |
| --- | --- | --- |
| Gen1 | 1.1.76 | fw3_ast_gen1 |
| Gen2 | 1.1.77 | fw3_ast_gen2 |
| Gen3 | R1005, 1.1.81 | fw3_ast_gen3 |

The app adds only Gen3 and links its static library. Gen3 loads its own adjacent FW3Ast.dll. Both directions use this DLL. It includes the R127 state permutation, routed parser and owned-input path. The application never searches for a research DLL or another installation. The generations share pinned third-party dependencies where appropriate. The original experiments and results remain outside the shipping build.

Run the following from FW3 Compress in an x64 Visual Studio environment. Gen1 and Gen2 use independent build trees, so the preprocessor, scheduler and engine can be developed without changing the application. Gen2 and Gen3 also require PowerShell 7 and clang-cl with ld.lld.

    cmake -S AST/Gen1 -B build/gen1 -A x64
    cmake --build build/gen1 --config Release --target fw3_ast_gen1
    cmake -S AST/Gen2 -B build/gen2 -A x64
    cmake --build build/gen2 --config Release --target fw3_ast_gen2
    cmake -S . -B build -A x64
    cmake --build build --config Release --target FW3CompressMsi

## Gen3 archive

The 48-byte little-endian header contains six 64-bit fields. They are FW3AST with version 3, original byte count, catalog offset, raw and stored catalog lengths, and a checksum over header fields and stored catalog. The intervening Gen3 stream concatenates regular files in catalog order. It uses bounded 80 MiB groups, adaptive packet cuts, aliases, inter-packet references, and independent frame checks. File I/O can run concurrently within a group. A spanning input keeps its read handle until the final slice. Restore scatters verified ranges into the existing staged-output and conflict handling code.

The catalog stores file size (all bits set for directories), Windows modification time, attributed packet bytes, a 32-bit path length and a UTF-8 relative path with slash separators. The three leading fields are 64 bits. A shorter stored length indicates raw DEFLATE. Checksums detect corruption and provide no authentication. Gen1 and Gen2 readers are absent. Selection still decodes the full shared stream.

## 1.1.81 release evidence, 2027-01-02

Gen3 adopts R1005 including sparse delta and bit-plane coding and the R811 shared command decoder. The app retains bounded 80 MiB groups and native file I/O. New packets may be unreadable by earlier releases. Older archives were not tested. Use commit 013789f as the base for historical research patches.

The Release CLI round-tripped 02-medium before installation and the installed CLI round-tripped 01-easy after installation. Each set contained 1,000 files. Paths, bytes and modification times matched after 20-thread compression and extraction. Integrity checks passed with one and 20 threads. A separate two-file archive packed with 20 threads and restored with one matched both original file hashes.

Windows listed one installation at 1.1.81. The MSI was 3,170,304 bytes and installed files totaled 7,605,028 bytes.

## 1.1.80 release evidence, 2027-01-01

Gen3 through R148. R134 can store short compressed packets (type 9, 96 through 131,071 input bytes). A 1.1.78 reader cannot decode that type. For a complete input between 4 and 80 MiB inclusive, R137 can restore in private RAM and R148 can encode with more than one worker directly into reserved packet space. Larger inputs stay on the bounded streaming path. R143 overlaps eligible NTFS output creation with decoding on fresh destinations.

NL Desktop D291 ran Gen3/release-test.ps1 against the administratively extracted MSI. The installed app was left untouched. All 4,000 files matched byte for byte and retained modification times. List, integrity, full and selected restore, Unicode, empty entries, ZIP, five invalid archives and nine size boundaries passed. A discarded 1.1.79 build missed displaced packet handling. The 8,388,609-byte regression now also requires identical serial and parallel archive bytes.

One run per 610,000,000-byte set, 20 workers, including process startup and storage.

| Input | Archive bytes | Pack ms | Test ms | Extract ms |
| --- | ---: | ---: | ---: | ---: |
| 01-easy | 50,819,969 | 167 | 56 | 230 |
| 02-medium | 220,898,406 | 221 | 115 | 267 |
| 03-hard | 591,911,244 | 228 | 147 | 277 |
| 04-random | 610,006,766 | 221 | 145 | 270 |

MSI 3,125,248 bytes. Twelve installed files total 7,379,236 bytes. UpgradeCode unchanged. SHA-256 digests follow.

    MSI        18F3F85282268349BDD95BC7A92ADC76D98C6E0604724D101E92B887AFE37C81
    fw3.exe    FFB8BCF89D33513B63FD0616DEF6EA780D50E09F1A7EB3A3B67FA987CA44FE62
    FW3Ast.dll B933EAEF4AD20EF759D46C3E72DB1114FB3ABD342D6B87483D0489E88C7B250C

## 1.1.78 release evidence, 2027-01-01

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
