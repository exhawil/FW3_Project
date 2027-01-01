@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D515 || exit /b 1
for %%w in (20) do (
 even.exe "index" %%w 4 10 FW3Ast.dll >ResultsGen3D515\index-%%w.csv 2>err.txt || exit /b 2
 echo index %%w OK
)
for %%w in (20) do (
 even.exe "audio" %%w 4 10 FW3Ast.dll >ResultsGen3D515\audio-%%w.csv 2>err.txt || exit /b 2
 echo audio %%w OK
)
for %%w in (20) do (
 even.exe "sprite" %%w 4 10 FW3Ast.dll >ResultsGen3D515\sprite-%%w.csv 2>err.txt || exit /b 2
 echo sprite %%w OK
)
for %%w in (20) do (
 even.exe "gray" %%w 4 10 FW3Ast.dll >ResultsGen3D515\gray-%%w.csv 2>err.txt || exit /b 2
 echo gray %%w OK
)
for %%w in (20) do (
 even.exe "sparse" %%w 4 10 FW3Ast.dll >ResultsGen3D515\sparse-%%w.csv 2>err.txt || exit /b 2
 echo sparse %%w OK
)
for %%w in (20) do (
 even.exe "walk" %%w 4 10 FW3Ast.dll >ResultsGen3D515\walk-%%w.csv 2>err.txt || exit /b 2
 echo walk %%w OK
)
for %%w in (20) do (
 even.exe "random32" %%w 4 10 FW3Ast.dll >ResultsGen3D515\random32-%%w.csv 2>err.txt || exit /b 2
 echo random32 %%w OK
)
for %%w in (20) do (
 even.exe "holdout" %%w 4 10 FW3Ast.dll >ResultsGen3D515\holdout-%%w.csv 2>err.txt || exit /b 2
 echo holdout %%w OK
)
for %%w in (20) do (
 even.exe "images" %%w 4 10 FW3Ast.dll >ResultsGen3D515\images-%%w.csv 2>err.txt || exit /b 2
 echo images %%w OK
)
for %%w in (20) do (
 even.exe "nls" %%w 4 10 FW3Ast.dll >ResultsGen3D515\nls-%%w.csv 2>err.txt || exit /b 2
 echo nls %%w OK
)
for %%w in (20) do (
 even.exe "admx" %%w 4 10 FW3Ast.dll >ResultsGen3D515\admx-%%w.csv 2>err.txt || exit /b 2
 echo admx %%w OK
)
for %%w in (20) do (
 even.exe "fonts" %%w 4 10 FW3Ast.dll >ResultsGen3D515\fonts-%%w.csv 2>err.txt || exit /b 2
 echo fonts %%w OK
)
for %%w in (20) do (
 even.exe "ttc" %%w 4 10 FW3Ast.dll >ResultsGen3D515\ttc-%%w.csv 2>err.txt || exit /b 2
 echo ttc %%w OK
)
for %%w in (20) do (
 even.exe "late" %%w 4 10 FW3Ast.dll >ResultsGen3D515\late-%%w.csv 2>err.txt || exit /b 2
 echo late %%w OK
)
for %%w in (20) do (
 even.exe "wow" %%w 4 10 FW3Ast.dll >ResultsGen3D515\wow-%%w.csv 2>err.txt || exit /b 2
 echo wow %%w OK
)
for %%w in (20) do (
 even.exe "drivers" %%w 4 10 FW3Ast.dll >ResultsGen3D515\drivers-%%w.csv 2>err.txt || exit /b 2
 echo drivers %%w OK
)
for %%w in (20) do (
 even.exe "libraries" %%w 4 10 FW3Ast.dll >ResultsGen3D515\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (20) do (
 even.exe "programs" %%w 4 10 FW3Ast.dll >ResultsGen3D515\programs-%%w.csv 2>err.txt || exit /b 2
 echo programs %%w OK
)
for %%w in (20) do (
 even.exe "managed" %%w 4 10 FW3Ast.dll >ResultsGen3D515\managed-%%w.csv 2>err.txt || exit /b 2
 echo managed %%w OK
)
for %%w in (20) do (
 even.exe "..\AST948Bench1231\Baseline\04-random" %%w 4 10 FW3Ast.dll >ResultsGen3D515\04-random-%%w.csv 2>err.txt || exit /b 2
 echo 04-random %%w OK
)
for %%w in (20) do (
 even.exe "..\AST948Bench1231\Baseline\03-hard" %%w 4 10 FW3Ast.dll >ResultsGen3D515\03-hard-%%w.csv 2>err.txt || exit /b 2
 echo 03-hard %%w OK
)
for %%w in (20) do (
 even.exe "..\AST948Bench1231\Baseline\01-easy" %%w 4 10 FW3Ast.dll >ResultsGen3D515\01-easy-%%w.csv 2>err.txt || exit /b 2
 echo 01-easy %%w OK
)
for %%w in (20) do (
 even.exe "..\AST948Bench1231\Baseline\02-medium" %%w 4 10 FW3Ast.dll >ResultsGen3D515\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
exit /b 0
