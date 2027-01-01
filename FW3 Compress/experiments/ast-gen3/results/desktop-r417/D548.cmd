@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D548 || exit /b 1
for %%w in (20) do (
 scout.exe "..\AST948Bench1231\Baseline\02-medium" %%w 4 01234567 FW3Ast.dll >ResultsGen3D548\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (20) do (
 scout.exe "inverted" %%w 4 01234567 FW3Ast.dll >ResultsGen3D548\inverted-%%w.csv 2>err.txt || exit /b 2
 echo inverted %%w OK
)
for %%w in (20) do (
 scout.exe "history" %%w 4 01234567 FW3Ast.dll >ResultsGen3D548\history-%%w.csv 2>err.txt || exit /b 2
 echo history %%w OK
)
exit /b 0
