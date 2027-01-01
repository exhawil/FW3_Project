@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D447 || exit /b 1
for %%w in (20) do (
 bench.exe "..\AST948Bench1231\Baseline\02-medium" %%w 6 012345 FW3Ast.dll >ResultsGen3D447\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
exit /b 0
