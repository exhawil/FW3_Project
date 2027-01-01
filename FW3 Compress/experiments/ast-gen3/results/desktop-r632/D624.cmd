@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D624 || exit /b 1
for %%w in (20) do (
 sweep.exe "..\AST948Bench1231\Baseline\03-hard" %%w 2 876543210 FW3Ast.dll >ResultsGen3D624\03-hard-%%w.csv 2>err.txt || exit /b 2
 echo 03-hard %%w OK
)
for %%w in (20) do (
 sweep.exe "original" %%w 2 876543210 FW3Ast.dll >ResultsGen3D624\original-%%w.csv 2>err.txt || exit /b 2
 echo original %%w OK
)
for %%w in (20) do (
 sweep.exe "..\AST948Bench1231\Baseline\02-medium" %%w 2 876543210 FW3Ast.dll >ResultsGen3D624\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (20) do (
 sweep.exe "libraries" %%w 2 876543210 FW3Ast.dll >ResultsGen3D624\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (20) do (
 sweep.exe "fonts" %%w 2 876543210 FW3Ast.dll >ResultsGen3D624\fonts-%%w.csv 2>err.txt || exit /b 2
 echo fonts %%w OK
)
for %%w in (20) do (
 sweep.exe "..\AST948Bench1231\Baseline\01-easy" %%w 2 876543210 FW3Ast.dll >ResultsGen3D624\01-easy-%%w.csv 2>err.txt || exit /b 2
 echo 01-easy %%w OK
)
exit /b 0
