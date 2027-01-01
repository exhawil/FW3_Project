@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D672 || exit /b 1
for %%w in (8 2) do (
 auto.exe "..\AST948Bench1231\Baseline\02-medium" %%w 6 01 FW3Ast.dll >ResultsGen3D672\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (8 2) do (
 auto.exe "repository" %%w 6 01 FW3Ast.dll >ResultsGen3D672\repository-%%w.csv 2>err.txt || exit /b 2
 echo repository %%w OK
)
for %%w in (8 2) do (
 auto.exe "libraries" %%w 6 01 FW3Ast.dll >ResultsGen3D672\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (8 2) do (
 auto.exe "managed" %%w 6 01 FW3Ast.dll >ResultsGen3D672\managed-%%w.csv 2>err.txt || exit /b 2
 echo managed %%w OK
)
for %%w in (8 2) do (
 auto.exe "legacy32" %%w 6 01 FW3Ast.dll >ResultsGen3D672\legacy32-%%w.csv 2>err.txt || exit /b 2
 echo legacy32 %%w OK
)
for %%w in (8 2) do (
 auto.exe "jumbo" %%w 6 01 FW3Ast.dll >ResultsGen3D672\jumbo-%%w.csv 2>err.txt || exit /b 2
 echo jumbo %%w OK
)
exit /b 0
