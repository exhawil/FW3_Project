@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D647 || exit /b 1
for %%w in (20) do (
 defer.exe "..\AST948Bench1231\Baseline\02-medium" %%w 6 01234 FW3Ast.dll >ResultsGen3D647\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (20) do (
 defer.exe "libraries" %%w 6 01234 FW3Ast.dll >ResultsGen3D647\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (20) do (
 defer.exe "managed" %%w 6 01234 FW3Ast.dll >ResultsGen3D647\managed-%%w.csv 2>err.txt || exit /b 2
 echo managed %%w OK
)
for %%w in (20) do (
 defer.exe "repository" %%w 6 01234 FW3Ast.dll >ResultsGen3D647\repository-%%w.csv 2>err.txt || exit /b 2
 echo repository %%w OK
)
for %%w in (20) do (
 defer.exe "original" %%w 6 01234 FW3Ast.dll >ResultsGen3D647\original-%%w.csv 2>err.txt || exit /b 2
 echo original %%w OK
)
for %%w in (20) do (
 defer.exe "fonts" %%w 6 01234 FW3Ast.dll >ResultsGen3D647\fonts-%%w.csv 2>err.txt || exit /b 2
 echo fonts %%w OK
)
exit /b 0
