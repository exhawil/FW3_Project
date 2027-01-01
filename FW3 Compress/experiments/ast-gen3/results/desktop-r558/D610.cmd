@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D610 || exit /b 1
for %%w in (1 20) do (
 cross.exe "libraries" %%w 1 10 FW3Ast.dll >ResultsGen3D610\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (1 20) do (
 cross.exe "managed" %%w 1 10 FW3Ast.dll >ResultsGen3D610\managed-%%w.csv 2>err.txt || exit /b 2
 echo managed %%w OK
)
for %%w in (1 20) do (
 cross.exe "..\AST948Bench1231\Baseline\02-medium" %%w 1 10 FW3Ast.dll >ResultsGen3D610\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
exit /b 0
