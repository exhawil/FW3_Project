@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D549 || exit /b 1
for %%w in (20) do (
 seed.exe "..\AST948Bench1231\Baseline\02-medium" %%w 4 012345 FW3Ast.dll >ResultsGen3D549\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (20) do (
 seed.exe "inverted" %%w 4 012345 FW3Ast.dll >ResultsGen3D549\inverted-%%w.csv 2>err.txt || exit /b 2
 echo inverted %%w OK
)
for %%w in (20) do (
 seed.exe "history" %%w 4 012345 FW3Ast.dll >ResultsGen3D549\history-%%w.csv 2>err.txt || exit /b 2
 echo history %%w OK
)
for %%w in (20) do (
 seed.exe "libraries" %%w 4 012345 FW3Ast.dll >ResultsGen3D549\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (20) do (
 seed.exe "..\AST948Bench1231\Baseline\01-easy" %%w 4 012345 FW3Ast.dll >ResultsGen3D549\01-easy-%%w.csv 2>err.txt || exit /b 2
 echo 01-easy %%w OK
)
for %%w in (20) do (
 seed.exe "..\AST948Bench1231\Baseline\03-hard" %%w 4 012345 FW3Ast.dll >ResultsGen3D549\03-hard-%%w.csv 2>err.txt || exit /b 2
 echo 03-hard %%w OK
)
exit /b 0
