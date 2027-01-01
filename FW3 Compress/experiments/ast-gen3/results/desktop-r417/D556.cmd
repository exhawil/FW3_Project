@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D556 || exit /b 1
for %%w in (1) do (
 selected.exe "..\AST948Bench1231\Baseline\02-medium" %%w 2 01 FW3Ast.dll >ResultsGen3D556\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (1) do (
 selected.exe "original" %%w 2 01 FW3Ast.dll >ResultsGen3D556\original-%%w.csv 2>err.txt || exit /b 2
 echo original %%w OK
)
exit /b 0
