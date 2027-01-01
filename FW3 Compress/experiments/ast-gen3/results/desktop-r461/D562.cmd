@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D562 || exit /b 1
for %%w in (20) do (
 floor.exe "inverted" %%w 4 01234567 FW3Ast.dll >ResultsGen3D562\inverted-%%w.csv 2>err.txt || exit /b 2
 echo inverted %%w OK
)
for %%w in (20) do (
 floor.exe "..\AST948Bench1231\Baseline\02-medium" %%w 4 01234567 FW3Ast.dll >ResultsGen3D562\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (20) do (
 floor.exe "original" %%w 4 01234567 FW3Ast.dll >ResultsGen3D562\original-%%w.csv 2>err.txt || exit /b 2
 echo original %%w OK
)
for %%w in (20) do (
 floor.exe "libraries" %%w 4 01234567 FW3Ast.dll >ResultsGen3D562\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
exit /b 0
