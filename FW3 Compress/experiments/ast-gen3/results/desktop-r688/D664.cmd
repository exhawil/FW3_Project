@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D664 || exit /b 1
for %%w in (20) do (
 rank.exe "..\AST948Bench1231\Baseline\02-medium" %%w 6 0123456 FW3Ast.dll >ResultsGen3D664\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (20) do (
 rank.exe "repository" %%w 6 0123456 FW3Ast.dll >ResultsGen3D664\repository-%%w.csv 2>err.txt || exit /b 2
 echo repository %%w OK
)
for %%w in (20) do (
 rank.exe "libraries" %%w 6 0123456 FW3Ast.dll >ResultsGen3D664\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (20) do (
 rank.exe "managed" %%w 6 0123456 FW3Ast.dll >ResultsGen3D664\managed-%%w.csv 2>err.txt || exit /b 2
 echo managed %%w OK
)
for %%w in (20) do (
 rank.exe "fonts" %%w 6 0123456 FW3Ast.dll >ResultsGen3D664\fonts-%%w.csv 2>err.txt || exit /b 2
 echo fonts %%w OK
)
for %%w in (20) do (
 rank.exe "original" %%w 6 0123456 FW3Ast.dll >ResultsGen3D664\original-%%w.csv 2>err.txt || exit /b 2
 echo original %%w OK
)
exit /b 0
