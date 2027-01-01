@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D381 || exit /b 1
for %%s in (02-medium) do for %%w in (20 1) do (
  paired.exe "..\AST948Bench1231\Baseline\%%s" %%w 6 01 FW3Ast.dll >ResultsGen3D381\%%s-%%w.csv 2>err.txt || exit /b 2
  echo %%s %%w OK
)

exit /b 0
