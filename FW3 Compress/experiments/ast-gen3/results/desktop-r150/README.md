# R150. Additional matches at a known displacement

Diagnostic only. Base 7d752b1, NL Desktop, D289. Run on the pre-1.1.80 checkout since historical research builders patch the exact stream sources. Run audit.ps1 with a fresh, existing, absolute scratch path. Place v148/audit.exe beside the 1.1.78 FW3Ast.dll on the desktop. For each of the four standard 610 MB panels, pass the panel directory as the sole argument. Concatenate rows under the header in audit.csv. Run audit.py audit.csv to summarize.

R148 already links repeated spans across different packets. For each existing reference, inspect both adjacent gaps at exactly the same source-to-target displacement. Collect all exact runs at least 4 KiB long. Prioritize longer disjoint additions, keeping the original 16-entry and 128 KiB residual limits. Recompress each affected packet and verify its full decoded bytes with the original source spans. Report actual packet bytes including checks, descriptors and compressed residual. The search is exhaustive for these adjacent gaps and displacements only. Other packets and group table lengths stay unchanged. No timing claims.

Only medium had eligible linked packets (53). The gaps below are bounded by the next original reference and source range. The range threshold limits the distance from each run to its starting reference.

| Range | Added spans | Added raw coverage | Net bytes saved | Packets smaller / larger |
| --- | ---: | ---: | ---: | ---: |
| 4 KiB | 37 | 309965 | 77314 | 14 / 7 |
| 64 KiB | 60 | 501598 | 61365 | 20 / 6 |
| 256 KiB | 72 | 575332 | 172977 | 25 / 4 |
| Whole gap | 73 | 583732 | 162984 | 25 / 5 |

Do not adopt. More exact coverage does not reliably lower encoded cost. At 64 KiB, one additional 6,527-byte copy increased the packet by 84,354 bytes. The raw coverage alone cannot predict changes to the residual parser and model. Next investigate cheap stability tests for the residual classification before extending search. No Silesia input or change to the released encoder.
