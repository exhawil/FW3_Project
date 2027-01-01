@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D386 || exit /b 1
for %%s in (01-easy 02-medium 03-hard 04-random) do for %%w in (20) do (
  adaptive.exe "..\AST948Bench1231\Baseline\%%s" %%w 8 01 FW3Ast.dll >ResultsGen3D386\%%s-%%w.csv 2>err.txt || exit /b 2
  echo %%s %%w OK
)

exit /b 0
