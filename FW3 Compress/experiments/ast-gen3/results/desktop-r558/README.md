# AST Gen3 R558-604. Detecting tables of three 32-bit words

**Adopt R604 on R557 (ffd7cc5) for private resident research.** Use the R557 stream headers with the [R604 backend patch](R604.patch). The research DLL adds private marker 130 for packets using this transform. Shipping Gen1, Gen2, Gen3, app, MSI and file I/O scheduling are unchanged. The installed decoder rejects the new marker.

## Result

NL Desktop, Core Ultra 7 265K, x64. Both arms use the same R557 scheduling, input and container. Arm 0 uses the existing Release DLL. Arm 1 uses the isolated R604 build. Each has its own encoder and decoder DLL instance, pools and contexts. The driver warms both then alternates order. Measurements include scheduling, encoding, private framing and integrity checking in memory. Input assembly, file I/O, process startup, clearing the destination and final full comparison are outside the timers. All reconstruction metadata counts toward size. The data do not estimate application or disk performance.

D604, D606 and D607 use eight, four and eight measured pairs per input respectively. D611 adds six pairs on the eleven inputs with size changes plus the Silesia tar, using an independently rebuilt DLL and a different workload order. Each table cell is a separate median in ms across all eligible rounds at 20 workers. Aggregate times below sum the arithmetic mean of each input exactly once. Some Windows samples may share files. Treat the sum as a workload comparison.

| Input | R557 B | R604 B | Reduction | Pack ms | Restore ms |
| --- | ---: | ---: | ---: | --- | --- |
| Managed | 81435350 | 79876514 | 1.91% | 44.363 to 43.803 | 20.328 to 19.739 |
| Libraries | 90616051 | 89147404 | 1.62% | 49.497 to 49.462 | 25.852 to 26.015 |
| Components | 90428043 | 89721069 | 0.78% | 42.275 to 41.534 | 16.912 to 17.236 |
| Medium 610 MB | 218288405 | 216178678 | 0.97% | 110.082 to 109.069 | 54.995 to 55.205 |
| SysWOW64 | 102772615 | 102686544 | 0.08% | 48.973 to 49.325 | 22.299 to 22.116 |
| Programs | 80838017 | 79881494 | 1.18% | 37.032 to 36.972 | 17.443 to 17.191 |
| Drivers | 58796737 | 58236305 | 0.95% | 35.239 to 34.801 | 13.684 to 13.176 |
| Reverse libraries | 91408423 | 89516817 | 2.07% | 47.895 to 47.737 | 21.519 to 21.864 |
| x86 components | 68154708 | 68145011 | 0.01% | 36.468 to 35.462 | 19.574 to 19.581 |
| Large system DLLs | 43368484 | 43228409 | 0.32% | 30.736 to 30.676 | 11.522 to 11.638 |
| Driver repository | 61440293 | 60841021 | 0.98% | 42.295 to 42.331 | 29.912 to 29.206 |
| Silesia tar | 67031624 | 67031624 | 0% | 36.119 to 36.941 | 14.536 to 14.399 |

* All 30 inputs fell from 2,651,389,744 to 2,641,301,884 bytes (-0.38%). Eleven shrank and 19 retained both size and stream fingerprint. Pack 901.840 to 898.966 ms (-0.32%), restore 443.884 to 446.458 ms (+0.58%). The first 30-input pass showed -0.42% pack and +0.89% restore. Treat speed as essentially flat. The eleven affected inputs alone saved 1.02% in size.
* The standard four 610 MB panels saved 2,109,727 bytes entirely on medium. Easy, hard and random kept their fingerprints. Silesia showed no size gain and its median pack time rose 2.28%. This does not establish the zstd speed target.
* The two fresh groups in [fresh.inc](fresh.inc) were first loaded after fixing the candidate. System32 DLLs larger than 16 MiB and DriverStore DLLs of at most 16 MiB total 433,133,152 raw bytes. The first comparison saved 739,347 bytes, with summed pack down 2.24% and restore up 2.61%. D611 confirmed both sizes. Older groups can share underlying content with DriverStore.
* D608 pins the single-worker process and uses four pairs each on libraries, managed, medium, Silesia and the two new groups. Total output 565,804,829 to 559,950,524 bytes (-1.03%), pack -0.53%, restore -0.23%. Width can change the stream boundaries.
* D609 uses a fresh process for each arm per input with one warm and two measured iterations. Peak process working set includes both pools, DLLs and resident buffers. Across seven inputs, changes ranged from -5.68 to +9.12 MiB. Medium went from 2318.48 to 2317.53 MiB. Large DLLs went from 783.12 to 792.24 MiB. One peak sample per arm is insufficient to claim lower memory use.

## Design and failed experiments

* D595 R558-565 scans eight candidate word distances per 8 KiB tile. Byte transposition, first differences, best-distance differences and signed folding were tested at two thresholds. A loose threshold enlarged managed data by up to 7.42 MB. D596 R566-574 uses SIMD, five strides and stricter rules. Arm 3 saved 8.93 MB on seven groups but cost 11.54% in summed pack time in the screen. D597-598 R575-583 reuses transformed scratch through AstPackOwned and varies minimum coverage. Even when profitable, copying a full 4 MiB frame for a small table was expensive.
* D599 records actual encoded jobs. Of 727 selected library tiles, 607 chose a three-word lag. On Silesia it was 18 of 171. D600 R584-591 probes three alignments for sequences of intervals. Two words form a short interval and the next interval begins shortly after it. Store the gap, interval length and third word separately. The signed third-word delta saved 8.52 MB in six groups but still cost 7.55% pack in that screen.
* D601 R592-597 moves the work into the mapped backend where the bytes are already copied and hashed. Compare plain, XOR and folded differences with two coverage choices. The most compact saved 4.83 MB. The selector now relies on unchanged probe bytes. D602-603 R598-603 tests SIMD and 2, 4, 8, 16 KiB, a hierarchy and restricting 4 KiB to unflagged tiles. The tail probe was moved before measurement so no phase can alter any other phase's samples. The 2 KiB choice saved 5.93 MB. Early screenings use few rounds and only guide selection.
* R604 fixes the 2 KiB transform in the backend. Each complete tile tests three 4-byte phases using three intervals at each end. Six hits select one phase. Gaps and lengths use modulo 32-bit subtraction. A folded signed difference predicts the third word. Four rows are transformed at a time into twelve byte planes covering 160 rows. The temporary is 1920 bytes, and the remaining bytes include both probes. The furthest head probe ends at byte 47, the transformed interval lies within [48,1976), and tail probes lie within [1980,2028). The decoder undoes the operand transform first and reconstructs each row by vector prefix sums. Selection never authorizes dropping bytes. All four-byte values, including wraparound, are reversible. Existing raw and encoded checks remain.
* Only previously mapped frames enter this path. The selected build has no user setting and no experimental selector. If a transform ran it replaces the 243 marker with 130 at the API boundary. The decoder also accepts ordinary markers. The evidence covers this PC and these inputs. Rare false positives may hurt other data.

## Verification and reproduction

The timed harness performed 1,574 exact restorations including warmups, 658 with the final comparison builds. D610 uses opposite worker counts (1 and 20) for pack and restore. D602 covers 3,672 guarded screening cases. D605 independently recomputes the scalar transform after phase selection, checks guarded SIMD output and inverse on 3,456 cases (1,584 active), then checks 64 original backend packets and 128 new-build packets on real DLL bytes. Of those, 86 used marker 130, half through AstPackOwned. The old reader rejected all 86. The new reader rejected 688 truncated, retagged or digest-altered packets. These tests are finite.

Run python -B report.py to check the CSVs. Arm rows give jobs, bytes saved, median ms, paired median time saving and wins for each phase. Each executable has a matching Python generator taking a fresh absolute directory and a PowerShell builder taking the same directory. Use Visual Studio 2022 x64 tools, the configured LLVM directory and the existing Release dependencies. To reconstruct the selected headers run python -B reference.py with a fresh absolute directory. All 12 matched compare.exe inputs. To build the selected research DLL run dll.ps1 with Scratch (a different fresh absolute directory), Llvm, Vcvars, an empty Extra string and Patch backend.py. It copies Gen3 before applying R604.patch. All seven patched files matched the selected.py prototype. The rebuilt DLL differed only at two bytes of the PE timestamp. D610-611 used this rebuild.

Each D-number command file is the corresponding run.cmd from the desktop staging folder beside AST948Bench1231. Inventory hashes refer to staged files before text normalization. D595-600 and D602 use the existing Release backend. D601 uses fuse.py and D603 vector.py, with matching duplicate reader DLLs. D604 onward uses the selected DLL as FW3Ast.dll and newread.dll, with the original Release DLL as release.dll and oldread.dll. Use fresh staging names for new runs. No binaries or datasets included.
