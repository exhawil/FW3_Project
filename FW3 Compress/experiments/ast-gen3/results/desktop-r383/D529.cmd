@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D529 || exit /b 1
for %%w in (20) do (
 past.exe "..\AST948Bench1231\Baseline\03-hard" %%w 4 012356 FW3Ast.dll >ResultsGen3D529\03-hard-%%w.csv 2>err.txt || exit /b 2
 echo 03-hard %%w OK
)
for %%w in (20) do (
 past.exe "..\AST948Bench1231\Baseline\02-medium" %%w 4 012356 FW3Ast.dll >ResultsGen3D529\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (20) do (
 past.exe "..\AST948Bench1231\Baseline\01-easy" %%w 4 012356 FW3Ast.dll >ResultsGen3D529\01-easy-%%w.csv 2>err.txt || exit /b 2
 echo 01-easy %%w OK
)
for %%w in (20) do (
 past.exe "original" %%w 4 012356 FW3Ast.dll >ResultsGen3D529\original-%%w.csv 2>err.txt || exit /b 2
 echo original %%w OK
)
for %%w in (20) do (
 past.exe "libraries" %%w 4 012356 FW3Ast.dll >ResultsGen3D529\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
exit /b 0
