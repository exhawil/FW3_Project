# FW3 Compress 1.1.77

Windows x64 CLI and Win32 archive viewer. ZIP remains the default for ordinary compression. Choose **FW3 AST로 압축하기** in the FW3 Compress Explorer menu or **FW3 AST** in the existing format dialog. The AST encoder automatically selects the handling of each block.

## FW3 AST

When extracting selected AST entries, FW3 checks the archive metadata and index, then verifies the selected file data and any shared history groups needed to restore it. Unrelated payloads and existing files skipped by the conflict policy are omitted unless another selected file needs them. Use `fw3 test archive.ast` to check every payload.

With `--changed-only`, FW3 compares verified AST data directly with existing files. Identical files keep their timestamps. When the contents differ, a temporary replacement is assembled and published only after verification and overwrite approval.

```powershell
.\fw3.exe compress "C:\Data\photos" --output "C:\Data\photos.ast"
.\fw3.exe list "C:\Data\photos.ast" --json
.\fw3.exe test "C:\Data\photos.ast"
.\fw3.exe extract "C:\Data\photos.ast" --output "D:\Restore" --on-conflict fail
```

FW3 Compress 1.1.77 reads FW3AST versions 1 and 2. Use 1.1.77 or later on an x86-64-v3 CPU (including AVX2 and BMI2) to extract new Duo compressed records. Older readers reject version 2. The writer automatically uses version 1 when it needs no Duo records, including on older CPUs. See [Duo format and release verification](src/ast/duo.md).

AST stores relative paths, ordinary file contents, empty directories and modification times. It rejects links and device inputs. Alternate streams and ACLs are outside this format. The reader checks metadata, record ranges and decoded contents. Checksums do not authenticate the creator. As with ZIP, a failed job may leave independent files that completed successfully.

AST supports selection, common-input exclusions, conflict handling and integrity tests. Split volumes, password protection, in-place editing, change preview and incremental updates are unavailable for AST. Use ZIP when sharing with recipients who lack an AST reader. See [local measurements](experiments/ast-pipeline/README.md#fw3-compress-1174-정식-빌드).

## Usage

```powershell
.\fw3.exe extract "C:\Downloads\sample.zip"
.\fw3.exe extract "sample.zip" --output "D:\Extracted" --threads auto
.\fw3.exe compress "C:\Data\photos" --output "C:\Data\photos.zip" --threads 8
.\fw3.exe compress "C:\Data\photos" "C:\Data\notes.txt" --output "C:\Data\bundle.zip"
.\fw3.exe extract "first.zip" "second.zip" --output "D:\Extracted"
.\fw3.exe extract "archive.7z"
.\fw3.exe compress "C:\Data\photos" --output "photos.7z" --volume-size 4293918720
.\fw3.exe extract "photos.7z.001"
.\FW3Compress.exe split "C:\Data\photos"
.\fw3.exe list "archive.zip"
.\fw3.exe test "archive.zip"
.\fw3.exe list "archive.zip" --json
.\fw3.exe extract "archive.zip" --preview-changes
.\fw3.exe compress "source" --exclude-common
.\fw3.exe update "archive.zip" --within "reports" --add "summary.txt" --remove "reports/old.txt"
.\fw3.exe extract "archive.zip" --include "folder" --include "readme.txt"
.\fw3.exe extract "archive.zip" --include-file "selection.txt"
.\FW3Compress.exe view "archive.zip"
.\FW3Compress.exe extract "C:\Downloads\sample.zip"
```

Extraction uses the archive's parent folder by default. When the ZIP has exactly one top-level directory and no top-level files, it extracts directly there. Otherwise it creates a directory named after the ZIP. `--output` changes the parent directory, not that rule. Existing files require a conflict choice unless a CLI policy is supplied. All source archives and their discovered volumes are protected from overwrite throughout a multi-archive extraction. The CLI returns 0 on success, 1 on failure and 2 on GUI cancellation, with an English diagnostic on stderr. `--threads auto` uses the logical CPU count, capped at 64; a numeric value must be 1–64. The progress window shows preparation, processing, and finalization. It reports 100% after the worker succeeds and publishes its results.

The Windows 11 context menu groups commands under FW3 Compress. Selecting multiple files and folders compresses them into one ZIP, named after the first selected item by default; use `--output` to choose the name. For split output, choose **나눠 압축하기** and select ZIP or 7z. The volume size defaults to 4,095 MiB for FAT32. Open **옵션** on the main toolbar to save a different default format or volume size. The split command also allows a one-time override. Multiple ZIP, 7z and RAR files are extracted one after another, with each archive applying the normal root-folder rule. When the selection contains other items, extract is hidden. If an output file or top-level input name conflicts, the GUI asks whether to overwrite, skip, or cancel. For duplicate input folders, overwrite chooses the later folder as a whole rather than merging the two. Overwritten files are replaced only after the new output is written and verified; completed files can remain if a later operation fails. File-versus-directory and reparse-point conflicts are rejected. Explorer passes selections using the Windows command line, which limits the combined path length to approximately 32,000 characters.

After a successful GUI operation, Explorer selects a created ZIP or a single extracted file, and opens the extracted folder for a folder or multiple files. CLI invocations do not open Explorer. Skipped outputs are not revealed.

FW3 ImageView uses the `image-stream` CLI command through binary stdin/stdout pipes. The session lists one archive, then reads individual entries by index from the same open archive. It creates no extraction files and never prompts for a password.

In the viewer, choose **옵션 → 테마**, select **밝은 테마** or **어두운 테마**, and click **적용**. The theme changes immediately and is restored the next time FW3 Compress opens. The viewer, progress window, and FW3 dialogs share the theme stored in `Documents\FW3 Data\FW3 Compress`.

Drag the vertical divider between the folder tree and file list to change the folder pane width. Release to save that width for the next session. Press Esc during a drag to cancel it.

Opening a ZIP, AST, 7z or RAR with FW3 Compress shows the archive paths, file extensions and uncompressed sizes. Press **Ctrl+O** to open an archive, **Ctrl+F** to search paths across the archive, and **F6** or **Shift+F6** to move between search, folders and files. Click a column heading or press **Ctrl+1** through **Ctrl+5** to sort by name, compressed size, original size, file type or modification date. Press the same shortcut again to reverse the order. Only visible columns can be sorted with these shortcuts. Select one or more files or folders and choose **선택 항목 풀기**, or use **전체 풀기** without selecting anything. A selected folder includes its descendants. The archive's original root-folder rule still determines the output location. The installer registers FW3 Compress as an available Open With and Default Apps handler, but does not replace an existing Windows default. Choose FW3 Compress for `.zip`, `.ast`, `.7z` and `.rar` in Windows Default Apps to make double-click open this viewer.

In the CLI, `--on-conflict ask` is the default and requires a console when a conflict occurs. For unattended use, choose `--on-conflict overwrite`, `--on-conflict skip`, or `--on-conflict fail`. `skip` on an existing output ZIP leaves it unchanged. Paths following `--` are always treated as input paths.

**무결성 검사** and the CLI `test` command verify the archive without extracting files. For encrypted archives, redirect a single UTF-8 password line into `fw3 test <archive> --password-stdin`. `--include-file` reads one UTF-8 archive-relative path per line. It follows the same selection and output rules as repeated `--include` arguments.

When compression encounters named `.git` or `node_modules` folders or `*.tmp` files, the GUI offers to exclude them for that job. The CLI uses the same rules with `compress --exclude-common`.

**변경 미리보기** compares archive entries with their intended destinations before writing. Select the added or changed rows to extract from the preview. `extract --preview-changes` prints the output directory and each file's status to stdout without creating output. `list --json` writes archive paths, directory flags, sizes, and UTC modification times as JSON.

**ZIP 편집** stages files and folders to add or replace and selected members to remove. **ZIP 변경 저장** applies the staged edits. Reopen the archive if another application changed it after the viewer loaded it. In the CLI, `update --within` sets the destination folder for the files and folders added in that command, and `--remove` takes an archive-relative path. **비밀번호 추가** protects an ordinary unencrypted ZIP in place with WinZip AES without recompressing Store or Deflate data. In the CLI, redirect a single UTF-8 password line into `fw3 protect <zip> --password-stdin`. ZIP member names remain visible.

Run `install-context-menu.ps1` to register classic Explorer verbs and `uninstall-context-menu.ps1` to remove them. On Windows 11 the classic verbs may appear under **Show more options** and are limited to individual selections. The packaged modern menu supports multiple selections.

## Design and limitations

ZIP and 7z creation record original modification times. Full extraction restores file modification times and the timestamps of explicit directory entries when available. Changed-only extraction leaves identical files and directory timestamps alone.

Ordinary ZIP uses speed-oriented DEFLATE level 1. For individual files of 32 MiB or more, the writer samples each 2 MiB chunk at up to three positions. It uses Store for an entirely incompressible member and can mix stored and compressed blocks within a DEFLATE member. Compression uses up to eight workers per file, preserving 32 KiB of previous input across chunk boundaries. When at least four independent 32–64 MiB files are available and multiple workers are enabled, they use file-level parallelism instead. Buffered file workers probe seven 32 KiB regions for inputs of at least 1 MiB and store the original if full compression would expand it. Sampling estimates compressibility. For same-sized inputs of at least 1 MiB, matching samples trigger SHA-256 verification; exact duplicates reuse compressed bytes but retain independent standard ZIP entries. Split ZIP and 7z select store/copy for the entire set when all nonempty inputs qualify, otherwise the DLL writer applies the selected level (0–9, default 1).

The ordinary ZIP worker buffer budget uses one eighth of available physical memory, with a 32 MiB floor and ceilings of 448 MiB for compression and 256 MiB for extraction. DEFLATE entries that exceed the extraction buffer budget use streaming miniz. Stored ZIP entries are copied from the mapped archive to a temporary output with incremental CRC verification. ZIP names use the UTF-8 flag or a valid Unicode Path extra field when available. Unmarked names are checked for UTF-8 and recognizable Korean or Japanese encodings, with CP437 as the fallback. See the split and encrypted archive section for the 7-Zip engine paths.

The installer registers ZIP and 7z extension icons without changing the default app. Windows may prioritize the active handler's ProgID icon. Where the selected ProgID is not shared with another extension, the installer also records and replaces that icon value for the current user; uninstall restores it only if it still points to FW3's installed icon. If a ProgID is shared, the installer avoids changing it and the icon may remain controlled by the default application. Changes in default app may also change the displayed icon.

Paths containing traversal, reserved Windows names, duplicate paths or symlinks are rejected, and output directories are checked for reparse points. These checks do not eliminate all time-of-check/time-of-use races if another process changes directories during extraction; use a private, trusted output directory. On cancellation or failure, the incomplete file or ZIP is removed; earlier completed files and empty directories can remain. Cancellation is cooperative and a currently running whole-file compression/decompression step must reach its next checkpoint. There is no durable-write guarantee before reporting success. Do not treat this early prototype as a security-hardened archive utility.

Opening the viewer or starting another archive-writing command checks for interrupted jobs. Cleanup uses the file identities recorded by FW3 and skips active jobs. Incomplete split volumes are rolled back while the first volume is still in staging. A set whose first volume was published is kept. Older leftovers without a work record and files whose identity changed are left in place. The CLI also provides `cleanup-interrupted` for a standalone check. Disk-full and disk-quota errors identify the affected output instead of reporting a damaged archive.

## Build

Use CMake 3.22 or newer, PowerShell 7 and LLVM with clang-cl and ld.lld. Set `AST_LLVM_DIR` in CMake to the LLVM binary directory if needed. Duo uses a separate pinned Zstd source tree in `vendor/ast1989`. The AST engine fetches pinned Zstd, LZ4 and xxHash sources on first configure. Their redistribution notices are in `vendor/AST-LICENSE.txt`. Keep `FW3 UI_Core` next to `FW3 Compress`. The build links UI Core into the viewer and the engine's own dialogs. Use an x64 Visual Studio developer command prompt with CMake:

```cmd
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

For a Visual Studio generator build, install WiX 4 and make `wix` available on PATH before configuring. The Release MSI target publishes `FW3Compress-Setup.msi` in the shared `FW3 Project` folder, replacing the previous copy.

```cmd
cmake --build build --config Release --target FW3CompressMsi
```

The MSI installs to `C:\Program Files\FW3 Compress` and registers FW3 Compress in **Windows Settings → Apps → Installed apps**. Installing over the legacy setup unregisters the current user's context menu before Windows Installer removes the previous shell DLL. The new menu is registered after the payload is installed. Historical `FW3Shell.dll.fw3old-*` backups created by the legacy installer are cleaned up during maintenance.

The MSI performs menu and file association registration through native Windows APIs. Updates remove the legacy `install.ps1`, `uninstall.ps1`, and `install.log` files from the installation directory. An empty installation folder can be reused.

Copy both executables next to each other. The tested build used the NMake generator and a static MSVC runtime.

`test.ps1` tests compression/extraction, empty entries, Unicode names, top-level folder rules and traversal rejection. `benchmark.ps1` creates a dataset directory and refuses to overwrite an existing dataset. Both need PowerShell 7 and write data beside the scripts. The benchmark requires the installed Microsoft Store edition of Bandizip. It generates 50 reproducible pseudo-random files (default 4 MiB each), verifies every result against SHA-256, alternates execution order, and records wall-clock process time. `-Dataset compressible` repeats a random 16 KiB block within each file. Verification is outside the timed region.

## Measured on this machine

Intel Core Ultra 7 265K, 20 logical processors; Bandizip Store 7.47.43.0; 50 files, 4 MiB each (200 MiB total); three runs per dataset. Median random-data times: FW3 0.0939 s, Bandizip 0.6980 s. Median compressible-data times: FW3 0.0840 s, Bandizip 0.6937 s. All 600 extracted files were checked by hash. Full runs are in `benchmark-results-random.json` and `benchmark-results-compressible.json`.

These are warm-cache synthetic workloads, not a general performance claim. The measurement includes process startup and Bandizip's GUI command path, uses normal buffered writes and does not force data to physical media. It does not establish cold-cache performance, other ZIP methods, smaller files, compression throughput, streaming performance, or sustained disk throughput. Bandizip command syntax is documented at https://www.bandisoft.com/bandizip/help/parameter/.

## Split and encrypted archives

Keep all volumes in the same folder. Split creation writes numbered byte streams such as archive.zip.001 and archive.7z.001. The reader also supports spanned ZIP sets ending in .zip with .z01 or .z001 parts. Open any numbered ZIP or 7z member through the viewer. For a multi-volume RAR, open the first .rar file. --volume-size takes bytes. The GUI uses a masked password dialog for encrypted data and headers. Redirect one UTF-8 password line with `--password-stdin` for CLI listing, extraction, or testing. When extracting multiple archives in one command, that password applies to the batch. The split writer and advanced reader load the unmodified x64 7z.dll directly from [7-Zip 26.06](https://github.com/ip7z/7zip/releases/tag/26.06). [Corresponding source](https://github.com/ip7z/7zip/releases/download/26.06/7z2606-src.tar.xz) and [license](vendor/7zip/LICENSE.txt).

The [ZIP writer benchmark](benchmark-zip-writer.ps1) compares two FW3 builds on six reproducible datasets. The [raw results](benchmark-zip-writer-results.json) record five measured runs per version and operation after warm-up, including elapsed milliseconds, peak working set in MiB and ZIP bytes.

### Incremental ZIP, parallel extraction and grouped 7z

Enable **증분 압축** in the viewer's options, or pass `--incremental` to `fw3 compress`. On first use it creates a normal ZIP. Subsequent runs compare the current input set with the existing destination. When the selection, contents, and modification times match, FW3 keeps the existing ZIP and prints `Unchanged:`. For an actual update, the standalone ZIP reuses verified unchanged members and reflects additions and deletions. Before publishing it, FW3 keeps the previous version at the next free numbered sibling path. A per-destination update lock coordinates FW3 incremental writers. Encrypted base archives are rejected.

For chunk-compressed DEFLATE entries of at least 32 MiB with up to 16,000 restart groups, FW3 records an optional central-directory extra field and resets compression history every 8 MiB. Standard readers can decode the same stream sequentially. FW3 decodes up to four groups at a time and checks the CRC before committing the file. For at least 512 pending files, all at most 64 KiB, automatic extraction samples 1, 2, 4 and 8 workers (subject to CPU count) on actual files and uses the fastest measured setting for the rest. An explicit numeric `--threads` bypasses tuning.

For split 7z with compressible inputs, the writer groups files using a 4 KiB content sample and recognizes TrueType and CFF outlines from OpenType table tags. Each group uses solid blocks limited to 16 MiB. Multiple groups are written to a temporary 7z first, then split into standard volumes; allow room on the output drive for both the staged archive and the volumes.

### Selective updates and recovery

- **바뀐 파일만 풀기** (`extract --changed-only`) compares decoded content against existing files. Identical files keep their timestamps. Different files follow the overwrite rules. Files present only on disk are kept. This works with ordinary ZIP and the 7-Zip reader, including split archives.
- **분할 파일 한 조각 복구 데이터 만들기** (`compress --volume-size BYTES --recovery`) writes a matching `.zip.fw3rec` or `.7z.fw3rec`. Keep it with the volumes under the same base name. Open the recovery file from the viewer's **열기** dialog, or use `fw3 repair name.zip.fw3rec`. It rebuilds one missing or corrupt volume using XOR parity and SHA-256 verification. The FW3-specific file requires about one volume of storage. Numbered archive files remain standard.
- Incremental ZIP tries an NTFS fast path. A per-user index binds the previous archive SHA-256 to the volume journal ID, file identity, USN and size. Unsupported filesystems, missing history, a changed base or a missing index fall back to byte comparison.
- The installer build checks a decimal 10 MB limit separately for itself and for the combined installed payload.

### Drag files out of the archive viewer

Drag selected rows from the file list, or drag a folder from the tree, onto a folder in Windows Explorer. Explorer receives the selected items under their own names, including subfolders and empty directories. The viewer supplies standard Windows virtual files, extracts their content on demand using the existing engine, and retains temporary files until the last transfer stream is released. The Shell virtual-file descriptor limits the relative name inside a dragged selection to 259 UTF-16 code units. For deeper paths use the selected-extraction toolbar command.

When an automatic output folder would collide with a same-named file inside a single-file archive (for example `song.opus.zip` beside `song.opus`), extraction uses the existing file conflict policy. For a different regular file blocking a multi-entry wrapper, FW3 picks a numbered folder.

## MSI 업데이트

설치해서 사용할 새 MSI를 빌드할 때는 [공통 MSI 업데이트 규칙](../AGENTS.md#배포)을 따릅니다. 설치 버전은 installer.wxs에서 올립니다.
