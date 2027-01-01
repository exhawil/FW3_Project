@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D645 || exit /b 1
for %%w in (20) do (
 measure.exe "..\AST948Bench1231\Baseline\02-medium" %%w 5 10 FW3Ast.dll >ResultsGen3D645\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (20) do (
 measure.exe "libraries" %%w 5 10 FW3Ast.dll >ResultsGen3D645\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (20) do (
 measure.exe "original" %%w 5 10 FW3Ast.dll >ResultsGen3D645\original-%%w.csv 2>err.txt || exit /b 2
 echo original %%w OK
)
for %%w in (20) do (
 measure.exe "..\AST948Bench1231\Baseline\03-hard" %%w 5 10 FW3Ast.dll >ResultsGen3D645\03-hard-%%w.csv 2>err.txt || exit /b 2
 echo 03-hard %%w OK
)
exit /b 0
