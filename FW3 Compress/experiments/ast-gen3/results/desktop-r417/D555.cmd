@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D555 || exit /b 1
for %%w in (8) do (
 selected.exe "..\AST948Bench1231\Baseline\02-medium" %%w 4 10 FW3Ast.dll >ResultsGen3D555\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (8) do (
 selected.exe "inverted" %%w 4 10 FW3Ast.dll >ResultsGen3D555\inverted-%%w.csv 2>err.txt || exit /b 2
 echo inverted %%w OK
)
for %%w in (8) do (
 selected.exe "history" %%w 4 10 FW3Ast.dll >ResultsGen3D555\history-%%w.csv 2>err.txt || exit /b 2
 echo history %%w OK
)
for %%w in (8) do (
 selected.exe "libraries" %%w 4 10 FW3Ast.dll >ResultsGen3D555\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (8) do (
 selected.exe "managed" %%w 4 10 FW3Ast.dll >ResultsGen3D555\managed-%%w.csv 2>err.txt || exit /b 2
 echo managed %%w OK
)
for %%w in (8) do (
 selected.exe "..\AST948Bench1231\Baseline\01-easy" %%w 4 10 FW3Ast.dll >ResultsGen3D555\01-easy-%%w.csv 2>err.txt || exit /b 2
 echo 01-easy %%w OK
)
for %%w in (8) do (
 selected.exe "..\AST948Bench1231\Baseline\03-hard" %%w 4 10 FW3Ast.dll >ResultsGen3D555\03-hard-%%w.csv 2>err.txt || exit /b 2
 echo 03-hard %%w OK
)
exit /b 0
