@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D451 || exit /b 1
for %%w in (1) do (
 plain.exe "..\AST948Bench1231\Baseline\02-medium" %%w 4 01 FW3Ast.dll >ResultsGen3D451\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (1) do (
 plain.exe "libraries" %%w 4 01 FW3Ast.dll >ResultsGen3D451\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (1) do (
 plain.exe "drivers" %%w 4 01 FW3Ast.dll >ResultsGen3D451\drivers-%%w.csv 2>err.txt || exit /b 2
 echo drivers %%w OK
)
exit /b 0
