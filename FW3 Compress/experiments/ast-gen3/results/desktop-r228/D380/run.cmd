@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D380 || exit /b 1
for %%s in (02-medium) do for %%w in (1 20) do (
  screen.exe "..\AST948Bench1231\Baseline\%%s" %%w 6 20 FW3Ast.dll >ResultsGen3D380\%%s-%%w.csv 2>err.txt || exit /b 2
  echo %%s %%w OK
)

exit /b 0
