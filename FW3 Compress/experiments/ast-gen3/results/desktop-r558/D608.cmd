@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D608 || exit /b 1
for %%w in (1) do (
 fresh.exe "libraries" %%w 4 01 FW3Ast.dll >ResultsGen3D608\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (1) do (
 fresh.exe "managed" %%w 4 01 FW3Ast.dll >ResultsGen3D608\managed-%%w.csv 2>err.txt || exit /b 2
 echo managed %%w OK
)
for %%w in (1) do (
 fresh.exe "..\AST948Bench1231\Baseline\02-medium" %%w 4 01 FW3Ast.dll >ResultsGen3D608\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (1) do (
 fresh.exe "original" %%w 4 01 FW3Ast.dll >ResultsGen3D608\original-%%w.csv 2>err.txt || exit /b 2
 echo original %%w OK
)
for %%w in (1) do (
 fresh.exe "jumbo" %%w 4 01 FW3Ast.dll >ResultsGen3D608\jumbo-%%w.csv 2>err.txt || exit /b 2
 echo jumbo %%w OK
)
for %%w in (1) do (
 fresh.exe "repository" %%w 4 01 FW3Ast.dll >ResultsGen3D608\repository-%%w.csv 2>err.txt || exit /b 2
 echo repository %%w OK
)
exit /b 0
