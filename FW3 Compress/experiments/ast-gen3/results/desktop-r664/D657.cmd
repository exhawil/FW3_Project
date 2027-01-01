@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D657 || exit /b 1
for %%w in (20 1) do (
 legacy.exe "..\AST948Bench1231\Baseline\02-medium" %%w 4 0 FW3Ast.dll >ResultsGen3D657\02-medium-%%w-0.csv 2>err.txt || exit /b 2
 final.exe "..\AST948Bench1231\Baseline\02-medium" %%w 4 1 FW3Ast.dll >ResultsGen3D657\02-medium-%%w-1.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (20 1) do (
 final.exe "repository" %%w 4 1 FW3Ast.dll >ResultsGen3D657\repository-%%w-1.csv 2>err.txt || exit /b 2
 legacy.exe "repository" %%w 4 0 FW3Ast.dll >ResultsGen3D657\repository-%%w-0.csv 2>err.txt || exit /b 2
 echo repository %%w OK
)
for %%w in (20 1) do (
 legacy.exe "libraries" %%w 4 0 FW3Ast.dll >ResultsGen3D657\libraries-%%w-0.csv 2>err.txt || exit /b 2
 final.exe "libraries" %%w 4 1 FW3Ast.dll >ResultsGen3D657\libraries-%%w-1.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (20 1) do (
 final.exe "original" %%w 4 1 FW3Ast.dll >ResultsGen3D657\original-%%w-1.csv 2>err.txt || exit /b 2
 legacy.exe "original" %%w 4 0 FW3Ast.dll >ResultsGen3D657\original-%%w-0.csv 2>err.txt || exit /b 2
 echo original %%w OK
)
for %%w in (20 1) do (
 legacy.exe "managed" %%w 4 0 FW3Ast.dll >ResultsGen3D657\managed-%%w-0.csv 2>err.txt || exit /b 2
 final.exe "managed" %%w 4 1 FW3Ast.dll >ResultsGen3D657\managed-%%w-1.csv 2>err.txt || exit /b 2
 echo managed %%w OK
)
for %%w in (20 1) do (
 final.exe "fonts" %%w 4 1 FW3Ast.dll >ResultsGen3D657\fonts-%%w-1.csv 2>err.txt || exit /b 2
 legacy.exe "fonts" %%w 4 0 FW3Ast.dll >ResultsGen3D657\fonts-%%w-0.csv 2>err.txt || exit /b 2
 echo fonts %%w OK
)
exit /b 0
