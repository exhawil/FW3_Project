@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D534 || exit /b 1
for %%w in (20) do (
 probe.exe "..\AST948Bench1231\Baseline\02-medium" %%w 7 0654321 FW3Ast.dll >ResultsGen3D534\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
exit /b 0
