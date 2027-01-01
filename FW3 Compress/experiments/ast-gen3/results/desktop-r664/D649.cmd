@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D649 || exit /b 1
for %%w in (20) do (
 rank.exe "..\AST948Bench1231\Baseline\02-medium" %%w 5 0123456 FW3Ast.dll >ResultsGen3D649\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (20) do (
 rank.exe "libraries" %%w 5 0123456 FW3Ast.dll >ResultsGen3D649\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (20) do (
 rank.exe "managed" %%w 5 0123456 FW3Ast.dll >ResultsGen3D649\managed-%%w.csv 2>err.txt || exit /b 2
 echo managed %%w OK
)
for %%w in (20) do (
 rank.exe "repository" %%w 5 0123456 FW3Ast.dll >ResultsGen3D649\repository-%%w.csv 2>err.txt || exit /b 2
 echo repository %%w OK
)
for %%w in (20) do (
 rank.exe "original" %%w 5 0123456 FW3Ast.dll >ResultsGen3D649\original-%%w.csv 2>err.txt || exit /b 2
 echo original %%w OK
)
for %%w in (20) do (
 rank.exe "fonts" %%w 5 0123456 FW3Ast.dll >ResultsGen3D649\fonts-%%w.csv 2>err.txt || exit /b 2
 echo fonts %%w OK
)
exit /b 0
