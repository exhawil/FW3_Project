@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D668 || exit /b 1
for %%w in (20) do (
 counts.exe "..\AST948Bench1231\Baseline\02-medium" %%w 0 14 FW3Ast.dll >ResultsGen3D668\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (20) do (
 counts.exe "repository" %%w 0 14 FW3Ast.dll >ResultsGen3D668\repository-%%w.csv 2>err.txt || exit /b 2
 echo repository %%w OK
)
for %%w in (20) do (
 counts.exe "libraries" %%w 0 14 FW3Ast.dll >ResultsGen3D668\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (20) do (
 counts.exe "managed" %%w 0 14 FW3Ast.dll >ResultsGen3D668\managed-%%w.csv 2>err.txt || exit /b 2
 echo managed %%w OK
)
for %%w in (20) do (
 counts.exe "fonts" %%w 0 14 FW3Ast.dll >ResultsGen3D668\fonts-%%w.csv 2>err.txt || exit /b 2
 echo fonts %%w OK
)
for %%w in (20) do (
 counts.exe "original" %%w 0 14 FW3Ast.dll >ResultsGen3D668\original-%%w.csv 2>err.txt || exit /b 2
 echo original %%w OK
)
exit /b 0
