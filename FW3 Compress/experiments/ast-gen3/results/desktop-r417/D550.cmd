@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D550 || exit /b 1
for %%w in (20) do (
 resolve.exe "..\AST948Bench1231\Baseline\02-medium" %%w 4 0321 FW3Ast.dll >ResultsGen3D550\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (20) do (
 resolve.exe "inverted" %%w 4 0321 FW3Ast.dll >ResultsGen3D550\inverted-%%w.csv 2>err.txt || exit /b 2
 echo inverted %%w OK
)
for %%w in (20) do (
 resolve.exe "history" %%w 4 0321 FW3Ast.dll >ResultsGen3D550\history-%%w.csv 2>err.txt || exit /b 2
 echo history %%w OK
)
for %%w in (20) do (
 resolve.exe "libraries" %%w 4 0321 FW3Ast.dll >ResultsGen3D550\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (20) do (
 resolve.exe "..\AST948Bench1231\Baseline\01-easy" %%w 4 0321 FW3Ast.dll >ResultsGen3D550\01-easy-%%w.csv 2>err.txt || exit /b 2
 echo 01-easy %%w OK
)
for %%w in (20) do (
 resolve.exe "..\AST948Bench1231\Baseline\03-hard" %%w 4 0321 FW3Ast.dll >ResultsGen3D550\03-hard-%%w.csv 2>err.txt || exit /b 2
 echo 03-hard %%w OK
)
exit /b 0
