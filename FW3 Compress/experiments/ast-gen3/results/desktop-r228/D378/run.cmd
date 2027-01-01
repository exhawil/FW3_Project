@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D378 || exit /b 1
for %%s in (02-medium 01-easy 03-hard) do for %%w in (1 20) do (
  meter.exe "..\AST948Bench1231\Baseline\%%s" %%w 2 0 FW3Ast.dll >ResultsGen3D378\%%s-%%w.csv 2>err.txt || exit /b 2
  echo %%s %%w OK
)

exit /b 0
