@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D547 || exit /b 1
for %%w in (20) do (
 bridge.exe "..\AST948Bench1231\Baseline\02-medium" %%w 5 01234 FW3Ast.dll >ResultsGen3D547\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (20) do (
 bridge.exe "inverted" %%w 5 01234 FW3Ast.dll >ResultsGen3D547\inverted-%%w.csv 2>err.txt || exit /b 2
 echo inverted %%w OK
)
for %%w in (20) do (
 bridge.exe "history" %%w 5 01234 FW3Ast.dll >ResultsGen3D547\history-%%w.csv 2>err.txt || exit /b 2
 echo history %%w OK
)
for %%w in (20) do (
 bridge.exe "..\AST948Bench1231\Baseline\03-hard" %%w 5 01234 FW3Ast.dll >ResultsGen3D547\03-hard-%%w.csv 2>err.txt || exit /b 2
 echo 03-hard %%w OK
)
for %%w in (20) do (
 bridge.exe "..\AST948Bench1231\Baseline\01-easy" %%w 5 01234 FW3Ast.dll >ResultsGen3D547\01-easy-%%w.csv 2>err.txt || exit /b 2
 echo 01-easy %%w OK
)
exit /b 0
