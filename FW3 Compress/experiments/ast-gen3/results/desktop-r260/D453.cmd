@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D453 || exit /b 1
for %%w in (20) do (
 rank.exe "managed" %%w 6 430 FW3Ast.dll >ResultsGen3D453\managed-%%w.csv 2>err.txt || exit /b 2
 echo managed %%w OK
)
for %%w in (20) do (
 rank.exe "programs" %%w 6 430 FW3Ast.dll >ResultsGen3D453\programs-%%w.csv 2>err.txt || exit /b 2
 echo programs %%w OK
)
for %%w in (20) do (
 rank.exe "..\AST948Bench1231\Baseline\03-hard" %%w 6 430 FW3Ast.dll >ResultsGen3D453\03-hard-%%w.csv 2>err.txt || exit /b 2
 echo 03-hard %%w OK
)
for %%w in (20) do (
 rank.exe "..\AST948Bench1231\Baseline\01-easy" %%w 6 430 FW3Ast.dll >ResultsGen3D453\01-easy-%%w.csv 2>err.txt || exit /b 2
 echo 01-easy %%w OK
)
for %%w in (20) do (
 rank.exe "libraries" %%w 6 430 FW3Ast.dll >ResultsGen3D453\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (20) do (
 rank.exe "..\AST948Bench1231\Baseline\02-medium" %%w 6 430 FW3Ast.dll >ResultsGen3D453\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
exit /b 0
