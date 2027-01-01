@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D540 || exit /b 1
for %%w in (1 20) do (
 swap.exe "..\AST948Bench1231\Baseline\02-medium" %%w 2 01 FW3Ast.dll >ResultsGen3D540\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (1 20) do (
 swap.exe "history" %%w 2 01 FW3Ast.dll >ResultsGen3D540\history-%%w.csv 2>err.txt || exit /b 2
 echo history %%w OK
)
exit /b 0
