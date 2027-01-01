@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D676 || exit /b 1
for %%w in (20) do (
 after.exe "..\AST948Bench1231\Baseline\02-medium" %%w 5 0 FW3Ast.dll >ResultsGen3D676\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (20) do (
 after.exe "repository" %%w 5 0 FW3Ast.dll >ResultsGen3D676\repository-%%w.csv 2>err.txt || exit /b 2
 echo repository %%w OK
)
for %%w in (20) do (
 after.exe "libraries" %%w 5 0 FW3Ast.dll >ResultsGen3D676\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (20) do (
 after.exe "managed" %%w 5 0 FW3Ast.dll >ResultsGen3D676\managed-%%w.csv 2>err.txt || exit /b 2
 echo managed %%w OK
)
for %%w in (20) do (
 after.exe "fonts" %%w 5 0 FW3Ast.dll >ResultsGen3D676\fonts-%%w.csv 2>err.txt || exit /b 2
 echo fonts %%w OK
)
for %%w in (20) do (
 after.exe "original" %%w 5 0 FW3Ast.dll >ResultsGen3D676\original-%%w.csv 2>err.txt || exit /b 2
 echo original %%w OK
)
exit /b 0
