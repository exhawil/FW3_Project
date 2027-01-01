@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D543 || exit /b 1
for %%w in (20) do (
 profile.exe "..\AST948Bench1231\Baseline\02-medium" %%w 3 01 FW3Ast.dll >ResultsGen3D543\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (20) do (
 profile.exe "inverted" %%w 3 01 FW3Ast.dll >ResultsGen3D543\inverted-%%w.csv 2>err.txt || exit /b 2
 echo inverted %%w OK
)
for %%w in (20) do (
 profile.exe "history" %%w 3 01 FW3Ast.dll >ResultsGen3D543\history-%%w.csv 2>err.txt || exit /b 2
 echo history %%w OK
)
for %%w in (20) do (
 profile.exe "..\AST948Bench1231\Baseline\01-easy" %%w 3 01 FW3Ast.dll >ResultsGen3D543\01-easy-%%w.csv 2>err.txt || exit /b 2
 echo 01-easy %%w OK
)
for %%w in (20) do (
 profile.exe "..\AST948Bench1231\Baseline\03-hard" %%w 3 01 FW3Ast.dll >ResultsGen3D543\03-hard-%%w.csv 2>err.txt || exit /b 2
 echo 03-hard %%w OK
)
exit /b 0
