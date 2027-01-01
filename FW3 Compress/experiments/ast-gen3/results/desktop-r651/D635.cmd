@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D635 || exit /b 1
for %%w in (20) do (
 batch.exe "original" %%w 6 023458 FW3Ast.dll >ResultsGen3D635\original-%%w.csv 2>err.txt || exit /b 2
 echo original %%w OK
)
for %%w in (20) do (
 batch.exe "..\AST948Bench1231\Baseline\01-easy" %%w 6 023458 FW3Ast.dll >ResultsGen3D635\01-easy-%%w.csv 2>err.txt || exit /b 2
 echo 01-easy %%w OK
)
for %%w in (20) do (
 batch.exe "..\AST948Bench1231\Baseline\02-medium" %%w 6 023458 FW3Ast.dll >ResultsGen3D635\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (20) do (
 batch.exe "..\AST948Bench1231\Baseline\03-hard" %%w 6 023458 FW3Ast.dll >ResultsGen3D635\03-hard-%%w.csv 2>err.txt || exit /b 2
 echo 03-hard %%w OK
)
for %%w in (20) do (
 batch.exe "..\AST948Bench1231\Baseline\04-random" %%w 6 023458 FW3Ast.dll >ResultsGen3D635\04-random-%%w.csv 2>err.txt || exit /b 2
 echo 04-random %%w OK
)
for %%w in (20) do (
 batch.exe "libraries" %%w 6 023458 FW3Ast.dll >ResultsGen3D635\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (20) do (
 batch.exe "fonts" %%w 6 023458 FW3Ast.dll >ResultsGen3D635\fonts-%%w.csv 2>err.txt || exit /b 2
 echo fonts %%w OK
)
for %%w in (20) do (
 batch.exe "managed" %%w 6 023458 FW3Ast.dll >ResultsGen3D635\managed-%%w.csv 2>err.txt || exit /b 2
 echo managed %%w OK
)
exit /b 0
