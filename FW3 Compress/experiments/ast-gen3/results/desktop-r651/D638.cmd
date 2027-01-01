@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D638 || exit /b 1
for %%w in (20) do (
 rank.exe "..\AST948Bench1231\Baseline\02-medium" %%w 4 098123456 FW3Ast.dll >ResultsGen3D638\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (20) do (
 rank.exe "original" %%w 4 098123456 FW3Ast.dll >ResultsGen3D638\original-%%w.csv 2>err.txt || exit /b 2
 echo original %%w OK
)
for %%w in (20) do (
 rank.exe "libraries" %%w 4 098123456 FW3Ast.dll >ResultsGen3D638\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (20) do (
 rank.exe "..\AST948Bench1231\Baseline\01-easy" %%w 4 098123456 FW3Ast.dll >ResultsGen3D638\01-easy-%%w.csv 2>err.txt || exit /b 2
 echo 01-easy %%w OK
)
for %%w in (20) do (
 rank.exe "fonts" %%w 4 098123456 FW3Ast.dll >ResultsGen3D638\fonts-%%w.csv 2>err.txt || exit /b 2
 echo fonts %%w OK
)
for %%w in (20) do (
 rank.exe "managed" %%w 4 098123456 FW3Ast.dll >ResultsGen3D638\managed-%%w.csv 2>err.txt || exit /b 2
 echo managed %%w OK
)
exit /b 0
