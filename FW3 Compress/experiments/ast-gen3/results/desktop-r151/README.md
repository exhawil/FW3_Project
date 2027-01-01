# R151 to R154. Separate fixed-output cost from sparse packet verification

NL Desktop, Core Ultra 7 265K. Base 67d67cb. Research only, including a private packet type. Gen1 and Gen2 sources and the installed decoder are unchanged. The frozen Silesia input was excluded.

## D293. 4 MiB developer panel breakdown

[Paired passes](block-pairs.csv) and [stage medians](cycles.csv). Four 610 MB panels of 1,000 files in sorted order, each divided into 146 independent blocks. Memory only. Persistent pool and codec contexts. Worker counts 1/20 pinned to masks 1/FFFFF. Two launch orders, one discarded warmup per arm per launch, four or six measured passes per arm respectively. Each pass restored and compared every byte. Stage sums overlap across lanes. Process cycles and wall time are separate. Relative changes below are medians of individual pair changes.

* Arm 0 is the Gen2 DLL. Arm 1 includes Gen3's routing and sparse encoder without the outer packet. Arm 2 includes probe, full packet, checksums and the fixed output start required by the block caller. Arm 3 (R152) transfers sparse data directly to the final body if there are no repeated landmarks. All R152 block lengths and fingerprints matched arm 2.
* On medium, single-worker inner encoding accounted for about 1,085 of 1,090 ms. No 13-byte displacements occurred on easy, medium or hard. Avoid extrapolating the random result to general or Silesia input.
* On random, all 146 packets required displacement. At 20 workers the fixed-start encoder dropped from 33.196 to 16.551 ms, winning all six pairs (-50.12% paired). At one worker 79.032 to 56.523 ms (-27.46%, 4/4). The released file path already tracks variable starting positions. It does not pay this particular full move on every random packet.
* Hard showed another issue. Of 146 blocks, 124 took profile 42, all compressed. Arm 2's summed outer costs at 20 workers were 169 worker-ms for packing and 227 for unpacking. The equivalent single-worker medians were 27.8 and 29.2 ms. This motivated D294.

## D294. R153 split sparse packet

[Paired passes](split-pairs.csv) and [medians](split.csv). Arm 2 is now R152. Arm 3 uses a private new packet (type 10) only for sparse compressed frames. Plain literals grow forward, command bytes grow backwards within the same output buffer, followed by a compacting move of the commands, their three-byte length and the eight-byte raw digest. No command count or new frame-sized scratch buffer. Decode walks the records in reverse storage order, consuming exactly the command area. All other packets retain their lengths and fingerprints.

The header binds the first 12 bytes and complete command trailer, including the raw checksum. Verify it before using any command. Every literal participates in the output hash during reconstruction. This replaces a separate pass hashing all encoded literals. It does remove the second checksum over those literals. These are accidental damage checks, not authentication. Do not publish decoded output before the final check passes. The format is incompatible with 1.1.80.

Hard now takes 591,990,202 bytes (-248). Wall time in ms, negative percent is faster.

| Workers | Encode before / after | Paired | Decode before / after | Paired |
| --- | ---: | ---: | ---: | ---: |
| 1 | 157.139 / 136.340 | -13.15% | 67.040 / 63.415 | -5.69% |
| 20 | 30.077 / 24.657 | -17.87% | 26.014 / 20.066 | -22.88% |

All 8 single and 12 parallel hard pairs improved in both directions. Random used Direct throughout. Its parallel paired changes were -0.08% and +0.15%. For R153, the split encoder timer includes metadata checks. The split decoder is wholly in the outer timer. Compare totals across arms.

D295/296 reached 199 split cases with 256 generated inputs, one short of required coverage. D297 extended the same generator to 320 inputs without lowering the gate. Guard pages, unaligned ends, 244 split and 76 Direct round trips, 6,588 bit changes, 1,220 truncations and 488 invalid first commands with recomputed table checksums all passed. This does not exhaust malformed inputs.

## D298. R154 in the resident stream

[Raw runs](stream.csv). Use the R148 planning, linking, threading and publication logic with private headers. The two arms execute in the same binary in alternating order. Full input comparison and input/output fingerprint checks after each pass. Each of five inputs contributed four timed pairs on one worker and six on 20 workers. Warmups use round -1. No NTFS file output in this test.

| Panel, 20 workers | Pack ms 148 / 154 | Paired | Restore ms 148 / 154 | Paired | Change in bytes |
| --- | ---: | ---: | ---: | ---: | ---: |
| Easy | 48.430 / 46.849 | -2.02% | 23.645 / 23.566 | +1.03% | 0 |
| Medium | 126.182 / 126.033 | +1.05% | 56.165 / 56.510 | +0.51% | 0 |
| Hard | 58.915 / 55.882 | -5.42% | 26.984 / 22.332 | -17.92% | -268 |
| Random | 17.810 / 17.881 | -0.13% | 17.237 / 17.186 | -0.08% | 0 |
| Separate mixed stream | 69.528 / 66.146 | -5.49% | 34.446 / 29.720 | -13.70% | -254 |

The independent mix uses the operating system DLL data generator from D287 with extra repeated fragments and an unaligned splice, 637,534,208 bytes. R154 won all six parallel restores on this and hard input. Single-worker medium lost all four pairs in both directions (+0.67% / +1.26%). R154 checks the classifier twice for non-sparse ordinary packets. Remove that duplicate before considering adoption. Test the full file path separately. Neither a release nor an adoption decision.

## Reproduce

Use the app Release dependencies and MSVC 2022. Run build.ps1, split.ps1, check.ps1 and stream.ps1 with an existing absolute scratch folder. Place executables and DLLs as in inventory.txt, using the preserved Gen2 build as Gen2.dll and 1.1.80 as FW3Ast.dll. Run each corresponding D script in its own fresh folder beside AST948Bench1231. All four panels must have 1,000 files and 610,000,000 bytes each. Use report.py on D293 raw.csv, report-split.py on D294 raw.csv and series.py with both paths in order. Running series.py without arguments reads the stored per-pass tables. SHA-256 values of local block logs are c55d6d75ce926ea12c20a52c34eeabc49cc46cb7f70bc78914d0cf9371dbd421 and b21b808477fe63a6279a0147974bbb328844c700ee133d54d522afb8d2cc14c2.
