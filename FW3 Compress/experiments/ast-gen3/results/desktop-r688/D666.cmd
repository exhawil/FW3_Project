@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D666 || exit /b 1
for %%w in (20) do (
 reason.exe "..\AST948Bench1231\Baseline\02-medium" %%w 0 14 FW3Ast.dll >ResultsGen3D666\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (20) do (
 reason.exe "original" %%w 0 14 FW3Ast.dll >ResultsGen3D666\original-%%w.csv 2>err.txt || exit /b 2
 echo original %%w OK
)
exit /b 0
