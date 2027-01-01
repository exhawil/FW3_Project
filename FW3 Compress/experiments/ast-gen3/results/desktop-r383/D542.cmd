@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D542 || exit /b 1
for %%w in (20) do (
 chosen.exe "history" %%w 12 10 FW3Ast.dll >ResultsGen3D542\history-%%w.csv 2>err.txt || exit /b 2
 echo history %%w OK
)
for %%w in (20) do (
 chosen.exe "..\AST948Bench1231\Baseline\02-medium" %%w 12 10 FW3Ast.dll >ResultsGen3D542\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
exit /b 0
