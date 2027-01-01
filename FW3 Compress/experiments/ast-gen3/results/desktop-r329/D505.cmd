@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D505 || exit /b 1
for %%w in (20) do (
 candidate.exe "..\AST948Bench1231\Baseline\02-medium" %%w 6 01 FW3Ast.dll >ResultsGen3D505\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (20) do (
 candidate.exe "..\AST948Bench1231\Baseline\01-easy" %%w 6 01 FW3Ast.dll >ResultsGen3D505\01-easy-%%w.csv 2>err.txt || exit /b 2
 echo 01-easy %%w OK
)
for %%w in (20) do (
 candidate.exe "..\AST948Bench1231\Baseline\03-hard" %%w 6 01 FW3Ast.dll >ResultsGen3D505\03-hard-%%w.csv 2>err.txt || exit /b 2
 echo 03-hard %%w OK
)
for %%w in (20) do (
 candidate.exe "..\AST948Bench1231\Baseline\04-random" %%w 6 01 FW3Ast.dll >ResultsGen3D505\04-random-%%w.csv 2>err.txt || exit /b 2
 echo 04-random %%w OK
)
for %%w in (20) do (
 candidate.exe "managed" %%w 6 01 FW3Ast.dll >ResultsGen3D505\managed-%%w.csv 2>err.txt || exit /b 2
 echo managed %%w OK
)
for %%w in (20) do (
 candidate.exe "programs" %%w 6 01 FW3Ast.dll >ResultsGen3D505\programs-%%w.csv 2>err.txt || exit /b 2
 echo programs %%w OK
)
for %%w in (20) do (
 candidate.exe "libraries" %%w 6 01 FW3Ast.dll >ResultsGen3D505\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (20) do (
 candidate.exe "drivers" %%w 6 01 FW3Ast.dll >ResultsGen3D505\drivers-%%w.csv 2>err.txt || exit /b 2
 echo drivers %%w OK
)
for %%w in (20) do (
 candidate.exe "wow" %%w 6 01 FW3Ast.dll >ResultsGen3D505\wow-%%w.csv 2>err.txt || exit /b 2
 echo wow %%w OK
)
for %%w in (20) do (
 candidate.exe "late" %%w 6 01 FW3Ast.dll >ResultsGen3D505\late-%%w.csv 2>err.txt || exit /b 2
 echo late %%w OK
)
for %%w in (20) do (
 candidate.exe "ttc" %%w 6 01 FW3Ast.dll >ResultsGen3D505\ttc-%%w.csv 2>err.txt || exit /b 2
 echo ttc %%w OK
)
for %%w in (20) do (
 candidate.exe "fonts" %%w 6 01 FW3Ast.dll >ResultsGen3D505\fonts-%%w.csv 2>err.txt || exit /b 2
 echo fonts %%w OK
)
for %%w in (20) do (
 candidate.exe "admx" %%w 6 01 FW3Ast.dll >ResultsGen3D505\admx-%%w.csv 2>err.txt || exit /b 2
 echo admx %%w OK
)
for %%w in (20) do (
 candidate.exe "nls" %%w 6 01 FW3Ast.dll >ResultsGen3D505\nls-%%w.csv 2>err.txt || exit /b 2
 echo nls %%w OK
)
for %%w in (20) do (
 candidate.exe "images" %%w 6 01 FW3Ast.dll >ResultsGen3D505\images-%%w.csv 2>err.txt || exit /b 2
 echo images %%w OK
)
for %%w in (20) do (
 candidate.exe "holdout" %%w 6 01 FW3Ast.dll >ResultsGen3D505\holdout-%%w.csv 2>err.txt || exit /b 2
 echo holdout %%w OK
)
for %%w in (20) do (
 candidate.exe "random32" %%w 6 01 FW3Ast.dll >ResultsGen3D505\random32-%%w.csv 2>err.txt || exit /b 2
 echo random32 %%w OK
)
for %%w in (20) do (
 candidate.exe "walk" %%w 6 01 FW3Ast.dll >ResultsGen3D505\walk-%%w.csv 2>err.txt || exit /b 2
 echo walk %%w OK
)
for %%w in (20) do (
 candidate.exe "sparse" %%w 6 01 FW3Ast.dll >ResultsGen3D505\sparse-%%w.csv 2>err.txt || exit /b 2
 echo sparse %%w OK
)
for %%w in (20) do (
 candidate.exe "gray" %%w 6 01 FW3Ast.dll >ResultsGen3D505\gray-%%w.csv 2>err.txt || exit /b 2
 echo gray %%w OK
)
for %%w in (20) do (
 candidate.exe "sprite" %%w 6 01 FW3Ast.dll >ResultsGen3D505\sprite-%%w.csv 2>err.txt || exit /b 2
 echo sprite %%w OK
)
for %%w in (20) do (
 candidate.exe "audio" %%w 6 01 FW3Ast.dll >ResultsGen3D505\audio-%%w.csv 2>err.txt || exit /b 2
 echo audio %%w OK
)
for %%w in (20) do (
 candidate.exe "index" %%w 6 01 FW3Ast.dll >ResultsGen3D505\index-%%w.csv 2>err.txt || exit /b 2
 echo index %%w OK
)
for %%w in (20) do (
 candidate.exe "longwords" %%w 6 01 FW3Ast.dll >ResultsGen3D505\longwords-%%w.csv 2>err.txt || exit /b 2
 echo longwords %%w OK
)
exit /b 0
