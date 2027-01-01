@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D551 || exit /b 1
for %%w in (20) do (
 mix.exe "..\AST948Bench1231\Baseline\02-medium" %%w 5 01432 FW3Ast.dll >ResultsGen3D551\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (20) do (
 mix.exe "inverted" %%w 5 01432 FW3Ast.dll >ResultsGen3D551\inverted-%%w.csv 2>err.txt || exit /b 2
 echo inverted %%w OK
)
for %%w in (20) do (
 mix.exe "rotated" %%w 5 01432 FW3Ast.dll >ResultsGen3D551\rotated-%%w.csv 2>err.txt || exit /b 2
 echo rotated %%w OK
)
for %%w in (20) do (
 mix.exe "history" %%w 5 01432 FW3Ast.dll >ResultsGen3D551\history-%%w.csv 2>err.txt || exit /b 2
 echo history %%w OK
)
for %%w in (20) do (
 mix.exe "split" %%w 5 01432 FW3Ast.dll >ResultsGen3D551\split-%%w.csv 2>err.txt || exit /b 2
 echo split %%w OK
)
exit /b 0
