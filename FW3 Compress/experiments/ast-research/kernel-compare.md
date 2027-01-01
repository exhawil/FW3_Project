# Isolating the sparse operator, 2021–2023

Test whether moving sparse reads and writes out of whole-program
optimization protects ordinary workloads from copy policy changes.
Use the [previous protocol](gap-move.md) on the i7-12700H. All four
arms use Duo 4, kernel 4, literal 5 and cluster 18. 1981 and 1989
are the archived classic and 2 KiB builds. 2022 and 2021 are their
respective counterparts with SEPARATE_SPARSE. Compile the new
[sparse unit](sparse-kernel.cpp) without LTO. In the new pair all
other local compiler objects match by hash except duo-gate.obj.
LLVM disassembly of that object differs only in one inline assembly
source location. This does not guarantee identical linked addresses.

[2021](results/2021.csv) and [2022](results/2022.csv) reproduce
[1993](results/1993.csv) exactly. For each run rank1993 with Baseline,
duo1981.dll and the respective new DLL. For both policies 13 and 18
check full encoded bytes and cross-restore every frame. Each new
decoder rejected 1,488 invalid inputs.

[2023](results/2023.csv) uses batch2023 with Baseline, duo1981.dll,
duo1989.dll, 18 and each dataset folder (02-medium, 03-hard, 01-easy,
04-random). Place duo2022.dll and duo2021.dll next to the executable.
One warmup plus four balanced orders per width. CPU 0 for one worker,
OS placement for twenty. Equal live contexts. Include 146 externally
delimited packets per 610 MB dataset. Compare every packet with 1981
and all output with input outside the timer. The 46,720 rows include
warmups. Run [kernel-compare.py](kernel-compare.py) to check results.
The script accepts the scratch folder to rebuild from 2023-<folder>.csv.

Median paired changes in elapsed time, percent. Negative is faster.
Each cell shows one worker followed by twenty.

|Set|1989 vs 1981 encode|1989 vs 1981 restore|2021 vs 1989 encode|2021 vs 1989 restore|
|---|---:|---:|---:|---:|
|Easy|+1.66 / −1.57|+0.20 / −1.28|−2.76 / −0.74|+4.58 / +1.13|
|Medium|−1.78 / +3.98|+5.38 / −3.27|+0.23 / −4.13|−4.86 / −2.12|
|Hard|−7.49 / −4.18|−18.81 / −22.14|+5.01 / −0.22|+3.38 / +0.44|
|Random|−2.11 / +0.54|−3.37 / −0.36|+6.21 / +0.06|−1.29 / +1.15|

Only hard has tag 244 (124 frames). Even within the isolated pair
2021 beats 2022 on hard restore by 14.54% and 20.40%, winning all
four pairs per width. This supports the copy change. In contrast
the earlier 2.96% medium single encode regression reversed direction
in this four-module experiment. Comparing 2021 with 1989 there gives
two wins out of four. No stable cause established. Isolation also
slows random single encode and easy single restore in all four pairs.
Keep the archived builds. No new Silesia run or release change.
