@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D388 || exit /b 1
for %%s in (01-easy 02-medium 03-hard 04-random) do (
 for %%a in (0 1) do (
  resident.exe "..\AST948Bench1231\Baseline\%%s" 20 2 %%a FW3Ast.dll >ResultsGen3D388\%%s-%%a.csv 2>err.txt || exit /b 2
 )
 echo %%s OK
)
safety.exe >ResultsGen3D388\checks.csv 2>err.txt || exit /b 3
exit /b 0
