@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D632 || exit /b 1
for %%w in (1) do (
 compare.exe "original" %%w 3 10 FW3Ast.dll >ResultsGen3D632\original-%%w.csv 2>err.txt || exit /b 2
 echo original %%w OK
)
for %%w in (1) do (
 compare.exe "fonts" %%w 3 10 FW3Ast.dll >ResultsGen3D632\fonts-%%w.csv 2>err.txt || exit /b 2
 echo fonts %%w OK
)
for %%w in (1) do (
 compare.exe "..\AST948Bench1231\Baseline\02-medium" %%w 3 10 FW3Ast.dll >ResultsGen3D632\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (1) do (
 compare.exe "libraries" %%w 3 10 FW3Ast.dll >ResultsGen3D632\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (1) do (
 compare.exe "managed" %%w 3 10 FW3Ast.dll >ResultsGen3D632\managed-%%w.csv 2>err.txt || exit /b 2
 echo managed %%w OK
)
exit /b 0
