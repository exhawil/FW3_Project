@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D389 || exit /b 1
for %%s in (04-random 03-hard) do for %%w in (20) do (
  resident.exe "..\AST948Bench1231\Baseline\%%s" %%w 10 01 FW3Ast.dll >ResultsGen3D389\%%s-%%w.csv 2>err.txt || exit /b 2
  echo %%s %%w OK
)

exit /b 0
