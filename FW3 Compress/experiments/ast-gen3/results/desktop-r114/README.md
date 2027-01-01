# Gen3 R114-124. How much can a three-byte repeat save?

Base fe4bead (R112 schedule and R107 private DLL). All inputs, runs
and round trips on NL Desktop, Core Ultra 7 265K. In-memory compression
of preplanned jobs, one pinned thread and 20 unpinned workers.
No file I/O in the timed sections. Through R123 use the installed 1.1.77
reader, exact packet checks per arm against its own warmup and full
byte comparison to source after each decode. Sizes include the 24-byte stream header, group headers, index
and packets. These streams do not carry a file tree.

## D232. Measure useful opportunities before changing the parse

[Instrumented source transform](audit114.py) keeps the packet stream
identical to R112. One untimed pass per arm, strict comparisons across
arms. Rows 0, 1, 2 of the route index are ordinary, mapped and text.
Counts in [census](census/counts.txt) include the unchanged text route.
At the first probe after a previous copy we already compare a recent
source and current data with one eight-byte XOR. A miss at +2 and on
both table entries may leave an exact three-byte match at +1 or +2.
The tape accepts length three. The current reader already supports it.

| Kind | Probe on medium | Hits | Overlap with next copy | Disjoint match bytes |
| --- | --- | ---: | ---: | ---: |
| 0 | +1, latest distance, length 3 | 847,691 | 131,540 | 2,148,453 |
| 1 | +2, latest distance, length 3 | 293,386 | 84,777 | 625,827 |
| 2 | +0, second distance, length 3 | 118,751 | 71,160 | 142,773 |
| 3 | +0, distinct third distance, length >=4 | 307,718 | 277,144 | 135,429 |

Kinds 2 and 3 are sampled after exhausting existing chains if twelve
bytes remain. Nearly 90% of third-distance hits overlap a subsequent
match, so we left that path alone. Conflicts mean the next R112 match
starts before the proposed copy ends. Blocked counts sum its whole
length. Gap0/1 split conflicts by number of leading literals. These
counts cannot be added to estimate savings. A changed parse can
change subsequent indices, commands, distances and entropy statistics.

## Screening

Each medium trial uses a 610,000,000-byte stream, one warm pair and
four measured pairs for each worker count. Arm 0 is R112, arm 1 the
trial. Alternate launch order. Median paired changes in elapsed time.
Positive is slower. R112 produces 220,895,009 bytes.

| Trial | Change | Saved bytes | Pack 1 | Pack 20 | Unpack 1 | Unpack 20 |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| [D233](three) R115 | accept +1 after table misses | 877,155 | +1.43% | +2.64% | +1.40% | -0.77% |
| [D234](extra) R116 | also accept +2 after misses | 1,119,169 | +1.72% | +6.04% | +0.77% | +0.47% |
| [D235](skip) R117 | omit both backfills and chain after +1 length 3 | 857,296 | +1.26% | +1.14% | +0.75% | -3.82% |
| [D236](direct) R118 | emit the literal and length 3 or 4 directly | 849,272 | +1.81% | +2.55% | +2.52% | -1.23% |
| [D238](merged) R119 | combine +1 and +2 tests before table resolution | 589,330 | +2.58% | +0.79% | +1.35% | +2.12% |
| [D239](tags) R120 | test both short alternatives only on negative table tags | 1,103,428 | +2.03% | +4.71% | +0.94% | -3.31% |
| [D240](single) R121 | one low-word comparison for +2 length >=3 | -93,260 | +1.27% | -0.90% | -0.17% | -4.13% |

R117 removes two identical hash inserts and a chain check, and R118
bypasses ordinary command emission and the post-match path for a
one-byte gap with a short match. R119 can preempt a longer table copy.
R120 uses both existing tags to avoid this. R121 also recovers a matching
preceding byte at +1. The one comparison does not guarantee a speedup
and the earlier short decision grew the stream.

[D237](exe116) repeated R116 on 511 distinct executables, 203,281,688
bytes, same manifest as the R102 study. Twelve pairs at each worker
count, including reversed arms. Packet bytes fell from 78,860,545 to
78,561,946. Pack +1.00% serial, +3.12% parallel, unpack +1.28% serial
and -2.30% parallel. Even outside medium the extra copies cost time.

## D241. What pays for the smaller packets?

[R122](cost/summary.txt) selects R112 or R116 once per process for
counters only. Each run checks strict byte equality against the
corresponding uninstrumented DLL as well as full input round trips.
The legacy CSV header is positional. The first three rows after it
count parser calls, commands, input and literal bytes by route.
The fourth counts tape writes, commands, encoded command bytes,
lengths 3 and 4, first rank with gap 1 or 2, fallback allocations
and rejected sizes. There were no rejections or fallback allocations.

On medium 6,005 parses covered 585,703,650 bytes in both trials.
Three-byte commands grew from zero to 1,293,511. Total commands
rose by 1,207,295 (+3.86%). Literal bytes before entropy coding fell
by 3,055,810. Command sections grew from 73,109,448 to 73,788,320
bytes (+678,872). Counters cover all direct writer calls, including
possible trials discarded by later block selection. They do not prove
where the extra CPU time was spent. On easy only 511 such commands
were emitted, with a net saving of 620 packet bytes.

## D242. Align lengths with different minimum copy sizes

The ordinary and mapped table routes normally require at least six
matching bytes. A recent distance can already win on four bytes in
R112 and three in R116. Pooling these two distributions without
alignment makes a single length distribution cover two peaks.

[Replay](replay123.py) rebuilds the real command section of each
direct tape with its actual entropy tables and bitstream. Lengths
3 through 18 use the first sixteen symbols with zero residual bits.
Rotate these symbols by k modulo 16 for the selected distance ranks.
Other symbols, extra bits and ranks stay intact. The inverse sees
the decoded gap and rank, so no per-command flags or new tables
are required. Trial 0 must reproduce the entire original section.
For every section and every variant the actual reader must recover
every original command after inversion. The outer driver restores
the original packets. This is a section experiment only. Changing
the interpretation in an archive requires separate versioning.

[Results](replay/summary.txt) show variant, net bytes saved, smaller
and larger section counts, gross savings and gross cost. Variants
1-4 shift ranks 1-3 by 1-4. Variants 5-8 use ranks 1-2, 9-12 use
rank 1, 13-16 use ranks 1-3 only after positive gaps. No per-block
oracle selection or estimated bits are used for net results.

| Command stream | Shift 2 on ranks 1 and 2 | Shift 3 on ranks 1 and 2 |
| --- | ---: | ---: |
| Easy, R112 | 43,694 | 64,039 |
| Medium, R112 | 172,599 | -205,225 |
| Easy, R116 | 43,671 | 64,191 |
| Medium, R116 | 178,491 | 278,416 |

A two-symbol shift aligns four-byte repeats with six-byte table
copies. A three-symbol shift aligns three-byte repeats instead.
The sign reverses on medium when the parser changes its minimum.
Use the two-symbol shift with R112 in the integrated experiment.

## R124. Experimental private packet reader and writer

[rotate124.py](rotate124.py) changes only the scratch DLL. It rotates
the match symbol before the histogram update, and inverts it when
the reader has decoded both the length and the distance rank.
A trailing byte in each native command section identifies shifted
direct commands (1) and ordinary commands (0). The size includes
that byte. No persistent archive is written. These private test
packets cannot be used with the installed reader. The [driver](driver.py)
uses each arm's own DLL to restore its packets. Both arms keep
separate decoder pools. The reported times include the symbol
operations on each side. No second compression or replay in timing.

| Desktop | Bytes R112 | Bytes R124 | Pack 1 | Pack 20 | Unpack 1 | Unpack 20 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| [D243](integrated) Easy | 50,816,646 | 50,778,141 | +2.93% | +5.04% | +7.36% | +0.99% |
| [D243](integrated) Medium | 220,895,009 | 220,728,400 | +1.84% | +4.21% | +5.25% | +1.20% |
| [D244](exe124) 511 EXEs | 78,860,545 | 78,823,657 | +2.69% | +1.72% | +5.16% | +1.55% |

All data restored byte for byte. The 166,609-byte integrated medium
saving and 38,505-byte easy saving include the trailer and actual
block selection. All twelve serial EXE pairs were slower in both
directions. No peak memory claim is made from the paired driver.

## Decision

Keep R112. Neither extending the admissible repeats down to three
bytes nor rotating length symbols per command recovered its execution
time. R116 and R124 are separate experiments. No app, format or
generation snapshot was replaced. The Silesia holdout stays frozen.

The new evidence points to a different test. Keep the ordinary
parser, count the short lengths by rank during table construction
and evaluate changing only entropy table construction. Charge table
descriptions and per-block flags against any benefit. Avoid another
per-command branch in the decoder. Compare against the earlier
[channel](../../../ast-research/channel.md) and
[joint](../../../ast-research/joint.md) trials before proposing
another context. Reuse the R123 replay as a bit-exact control.

## Reproduction

1. Start at fe4bead. Build a private control using route-build.ps1.
   Use [build.ps1](build.ps1) with Control pointing to that directory,
   a new Scratch path per trial and Trial equal to the script stem.
   In order use audit114, short115, short116, fast117, direct118,
   merge119, both120, one121, cost122, replay123 and rotate124. Transforms only
   touch scratch copies. Keep scratch DLLs separate from the app.
2. Use the paired82.exe from that trial, installed 1.1.77 FW3Ast.dll,
   control.dll, route.dll, panel directory, worker count, pair count.
   For D232 use one worker and zero pairs for easy, medium and hard.
   Save stderr as counts-PANEL.csv and normalize using normalize.py.
   Use four pairs and both worker counts for the medium screens.
   For D237 use D206's exe.ps1 with the trial driver named paired87.exe
   and run the R102 exe.py with the absolute output folder. Source
   hashes and lengths matched the R102 exe103 list. Use ram.py on
   each individual medium trial folder.
3. For D241 and D242 run a fresh process for each arm, one worker
   and zero measured pairs. Unset AST_TRIPLES_122 with R112 as the
   first DLL and set it to 1 with R116 as the first DLL. In both
   cases use the instrumented DLL second. Save stderr in the same way
   as D232, retaining the default header. Use cost.py and compare.py.
   Ignore all timing fields from these diagnostic runs.
4. For D243 use the paired driver built alongside rotate124 with
   matching encoders and decoders. Use the same arguments as in
   step 2. The first DLL argument is unused in this private driver.
   Run the medium and easy panels. The driver aborts if a packet
   changes within an arm or any byte of a restored input differs.
   For D244 use the D237 recipe with this private driver and DLL,
   retaining both argument orders. Both EXE trials used the same
   source list. All transforms were replayed and checked against the
   build inputs. [Inventory](inventory.txt) lists transferred code
   hashes. No input streams or experimental binaries are included.
