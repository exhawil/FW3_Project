@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D662 || exit /b 1
for %%w in (20) do (
 early.exe "..\AST948Bench1231\Baseline\02-medium" %%w 5 0123567 FW3Ast.dll >ResultsGen3D662\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (20) do (
 early.exe "repository" %%w 5 0123567 FW3Ast.dll >ResultsGen3D662\repository-%%w.csv 2>err.txt || exit /b 2
 echo repository %%w OK
)
for %%w in (20) do (
 early.exe "libraries" %%w 5 0123567 FW3Ast.dll >ResultsGen3D662\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (20) do (
 early.exe "managed" %%w 5 0123567 FW3Ast.dll >ResultsGen3D662\managed-%%w.csv 2>err.txt || exit /b 2
 echo managed %%w OK
)
for %%w in (20) do (
 early.exe "fonts" %%w 5 0123567 FW3Ast.dll >ResultsGen3D662\fonts-%%w.csv 2>err.txt || exit /b 2
 echo fonts %%w OK
)
for %%w in (20) do (
 early.exe "original" %%w 5 0123567 FW3Ast.dll >ResultsGen3D662\original-%%w.csv 2>err.txt || exit /b 2
 echo original %%w OK
)
exit /b 0
