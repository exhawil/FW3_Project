# AST reference search 888–890

## Search cost

888 isolated the ordinary reference splitter on the first 200 MB file in each fixed set, grouped into 8 MiB windows and 1 MiB frames. The probe feeds the splitter even when the full planner would choose a transform. It checks command and literal digests before timing, then rotates six variants over 12 trials. Single-thread medians in ms.

| Set | CRT search | 64-byte SSE2 | SSE2 + 64-bit slots |
|---|---:|---:|---:|
| Easy | 17.95 | 16.46 | 15.97 |
| Medium | 27.59 | 26.05 | 25.52 |
| Hard | 23.94 | 21.82 | 19.02 |
| Random | 20.62 | 18.05 | 15.25 |

889 compared packing tags into the epoch byte, separate one-byte tags and wider slots. Packing forced more frequent dictionary clearing. Separate tags retained the existing epoch behavior and cost 32 KiB per dictionary, 640 KiB for 20 dictionaries. The 889 medians for separate tags with SSE2 were 16.43, 24.54, 18.95 and 15.60 ms.

890 uses SSE2 when available, preserving the first matching byte and falling back to bounded memchr for the tail or a scalar build. Only unequal tags skip a history load. Matching tags still require exact comparisons. Search modes with a second candidate must check it even if the nearest candidate has a different tag. No change to copy commands, file format or decoder.

## Full in-memory archive

Alternating pairs, one warmup and four measured trials. The control and candidate share the same allocation layout. Index generation is included, input loading and restore verification are outside the compression timer. All restores match original data, and compressed record digests match across both modes and thread counts.

| Set | Encode 1 ms | Encode 20 ms |
|---|---:|---:|
| Easy | 683.92 → 685.29 | 96.57 → 96.99 |
| Medium | 1403.28 → 1380.49 | 194.83 → 195.87 |
| Hard | 189.20 → 177.18 | 77.55 → 74.75 |
| Random | 101.52 → 87.37 | 51.12 → 49.62 |

The improvement is concentrated on incompressible inputs. Differences below one percent on the text and medium sets at 20 workers are inconclusive.

## Historical context

The four fixed sets contain 2.44 GB in 4000 files. Totals sum one RAM record run per set per worker count. They exclude disk I/O, directory metadata, separate planning and post-restore comparison. 107 uses the original research order and grouping. 189, 887 and 890 use the ordinary records path. 107 and 189 use archived results and were not rerun. Full archive timings above are a different measurement.

| Experiment | Encode 1 | Encode 20 | Decode 1 | Decode 20 | Payload bytes |
|---|---:|---:|---:|---:|---:|
| 107 | 4466.644 | 804.423 | 1474.015 | 304.904 | 1526845942 |
| 189 | 3380.664 | 661.671 | 1255.664 | 274.479 | 1529743035 |
| 887 | 2814.136 | 594.961 | 995.579 | 235.898 | 1528780844 |
| 890 | 2893.964 | 590.165 | 1014.014 | 240.456 | 1528780844 |

Do not attribute small differences between individual runs to the patch. In particular 890 did not change the decoder. The initial research payload is 1,934,902 bytes smaller than the latest. The latest payload is 962,191 bytes smaller than 189.

25 tests passed after a clean build, including both scalar and SIMD boundary cases. Release CLI verified SHA-256 and modification times for 4000 restored files, seven cross-version cases against 887, corrupt references, conflicts and recovery. Raw data under AST Bench/reference-search-890.
