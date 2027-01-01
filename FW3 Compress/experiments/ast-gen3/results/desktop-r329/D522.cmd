@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D522 || exit /b 1
for %%w in (20) do (
 selected.exe "..\AST948Bench1231\Baseline\02-medium" %%w 4 01 FW3Ast.dll >ResultsGen3D522\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (20) do (
 selected.exe "..\AST948Bench1231\Baseline\01-easy" %%w 4 01 FW3Ast.dll >ResultsGen3D522\01-easy-%%w.csv 2>err.txt || exit /b 2
 echo 01-easy %%w OK
)
for %%w in (20) do (
 selected.exe "..\AST948Bench1231\Baseline\03-hard" %%w 4 01 FW3Ast.dll >ResultsGen3D522\03-hard-%%w.csv 2>err.txt || exit /b 2
 echo 03-hard %%w OK
)
for %%w in (20) do (
 selected.exe "..\AST948Bench1231\Baseline\04-random" %%w 4 01 FW3Ast.dll >ResultsGen3D522\04-random-%%w.csv 2>err.txt || exit /b 2
 echo 04-random %%w OK
)
for %%w in (20) do (
 selected.exe "managed" %%w 4 01 FW3Ast.dll >ResultsGen3D522\managed-%%w.csv 2>err.txt || exit /b 2
 echo managed %%w OK
)
for %%w in (20) do (
 selected.exe "programs" %%w 4 01 FW3Ast.dll >ResultsGen3D522\programs-%%w.csv 2>err.txt || exit /b 2
 echo programs %%w OK
)
for %%w in (20) do (
 selected.exe "libraries" %%w 4 01 FW3Ast.dll >ResultsGen3D522\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (20) do (
 selected.exe "drivers" %%w 4 01 FW3Ast.dll >ResultsGen3D522\drivers-%%w.csv 2>err.txt || exit /b 2
 echo drivers %%w OK
)
for %%w in (20) do (
 selected.exe "wow" %%w 4 01 FW3Ast.dll >ResultsGen3D522\wow-%%w.csv 2>err.txt || exit /b 2
 echo wow %%w OK
)
for %%w in (20) do (
 selected.exe "late" %%w 4 01 FW3Ast.dll >ResultsGen3D522\late-%%w.csv 2>err.txt || exit /b 2
 echo late %%w OK
)
for %%w in (20) do (
 selected.exe "ttc" %%w 4 01 FW3Ast.dll >ResultsGen3D522\ttc-%%w.csv 2>err.txt || exit /b 2
 echo ttc %%w OK
)
for %%w in (20) do (
 selected.exe "fonts" %%w 4 01 FW3Ast.dll >ResultsGen3D522\fonts-%%w.csv 2>err.txt || exit /b 2
 echo fonts %%w OK
)
for %%w in (20) do (
 selected.exe "admx" %%w 4 01 FW3Ast.dll >ResultsGen3D522\admx-%%w.csv 2>err.txt || exit /b 2
 echo admx %%w OK
)
for %%w in (20) do (
 selected.exe "nls" %%w 4 01 FW3Ast.dll >ResultsGen3D522\nls-%%w.csv 2>err.txt || exit /b 2
 echo nls %%w OK
)
for %%w in (20) do (
 selected.exe "images" %%w 4 01 FW3Ast.dll >ResultsGen3D522\images-%%w.csv 2>err.txt || exit /b 2
 echo images %%w OK
)
for %%w in (20) do (
 selected.exe "holdout" %%w 4 01 FW3Ast.dll >ResultsGen3D522\holdout-%%w.csv 2>err.txt || exit /b 2
 echo holdout %%w OK
)
for %%w in (20) do (
 selected.exe "random32" %%w 4 01 FW3Ast.dll >ResultsGen3D522\random32-%%w.csv 2>err.txt || exit /b 2
 echo random32 %%w OK
)
for %%w in (20) do (
 selected.exe "walk" %%w 4 01 FW3Ast.dll >ResultsGen3D522\walk-%%w.csv 2>err.txt || exit /b 2
 echo walk %%w OK
)
for %%w in (20) do (
 selected.exe "sparse" %%w 4 01 FW3Ast.dll >ResultsGen3D522\sparse-%%w.csv 2>err.txt || exit /b 2
 echo sparse %%w OK
)
for %%w in (20) do (
 selected.exe "gray" %%w 4 01 FW3Ast.dll >ResultsGen3D522\gray-%%w.csv 2>err.txt || exit /b 2
 echo gray %%w OK
)
for %%w in (20) do (
 selected.exe "sprite" %%w 4 01 FW3Ast.dll >ResultsGen3D522\sprite-%%w.csv 2>err.txt || exit /b 2
 echo sprite %%w OK
)
for %%w in (20) do (
 selected.exe "audio" %%w 4 01 FW3Ast.dll >ResultsGen3D522\audio-%%w.csv 2>err.txt || exit /b 2
 echo audio %%w OK
)
for %%w in (20) do (
 selected.exe "index" %%w 4 01 FW3Ast.dll >ResultsGen3D522\index-%%w.csv 2>err.txt || exit /b 2
 echo index %%w OK
)
exit /b 0
