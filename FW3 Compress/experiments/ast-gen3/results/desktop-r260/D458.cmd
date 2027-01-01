@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D458 || exit /b 1
for %%w in (16 20) do (
 bounded.exe "..\AST948Bench1231\Baseline\02-medium" %%w 8 10 FW3Ast.dll >ResultsGen3D458\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (16 20) do (
 bounded.exe "libraries" %%w 8 10 FW3Ast.dll >ResultsGen3D458\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (16 20) do (
 bounded.exe "..\AST948Bench1231\Baseline\01-easy" %%w 8 10 FW3Ast.dll >ResultsGen3D458\01-easy-%%w.csv 2>err.txt || exit /b 2
 echo 01-easy %%w OK
)
for %%w in (16 20) do (
 bounded.exe "managed" %%w 8 10 FW3Ast.dll >ResultsGen3D458\managed-%%w.csv 2>err.txt || exit /b 2
 echo managed %%w OK
)
for %%w in (16 20) do (
 bounded.exe "wow" %%w 8 10 FW3Ast.dll >ResultsGen3D458\wow-%%w.csv 2>err.txt || exit /b 2
 echo wow %%w OK
)
for %%w in (16 20) do (
 bounded.exe "late" %%w 8 10 FW3Ast.dll >ResultsGen3D458\late-%%w.csv 2>err.txt || exit /b 2
 echo late %%w OK
)
exit /b 0
