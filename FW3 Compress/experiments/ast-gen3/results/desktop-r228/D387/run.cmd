@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D387 || exit /b 1
for %%s in (04-random 03-hard 02-medium 01-easy) do (
  resident.exe "..\AST948Bench1231\Baseline\%%s" 20 6 10 FW3Ast.dll >ResultsGen3D387\%%s-20.csv 2>err.txt || exit /b 2
  echo %%s OK
)
for %%s in (programs libraries managed drivers) do (
  resident.exe %%s 20 6 01 FW3Ast.dll >ResultsGen3D387\%%s-20.csv 2>err.txt || exit /b 3
  echo %%s OK
)
exit /b 0
