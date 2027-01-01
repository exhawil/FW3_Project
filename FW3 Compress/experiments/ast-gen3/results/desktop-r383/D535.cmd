@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D535 || exit /b 1
for %%w in (20 8) do (
 chosen.exe "..\AST948Bench1231\Baseline\02-medium" %%w 6 01 FW3Ast.dll >ResultsGen3D535\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (20 8) do (
 chosen.exe "history" %%w 6 01 FW3Ast.dll >ResultsGen3D535\history-%%w.csv 2>err.txt || exit /b 2
 echo history %%w OK
)
for %%w in (20 8) do (
 chosen.exe "rotated" %%w 6 01 FW3Ast.dll >ResultsGen3D535\rotated-%%w.csv 2>err.txt || exit /b 2
 echo rotated %%w OK
)
for %%w in (20 8) do (
 chosen.exe "inverted" %%w 6 01 FW3Ast.dll >ResultsGen3D535\inverted-%%w.csv 2>err.txt || exit /b 2
 echo inverted %%w OK
)
for %%w in (20 8) do (
 chosen.exe "split" %%w 6 01 FW3Ast.dll >ResultsGen3D535\split-%%w.csv 2>err.txt || exit /b 2
 echo split %%w OK
)
exit /b 0
