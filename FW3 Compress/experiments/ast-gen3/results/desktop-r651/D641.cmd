@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D641 || exit /b 1
for %%w in (8) do (
 auto.exe "..\AST948Bench1231\Baseline\02-medium" %%w 5 01 FW3Ast.dll >ResultsGen3D641\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (8) do (
 auto.exe "original" %%w 5 01 FW3Ast.dll >ResultsGen3D641\original-%%w.csv 2>err.txt || exit /b 2
 echo original %%w OK
)
for %%w in (8) do (
 auto.exe "..\AST948Bench1231\Baseline\01-easy" %%w 5 01 FW3Ast.dll >ResultsGen3D641\01-easy-%%w.csv 2>err.txt || exit /b 2
 echo 01-easy %%w OK
)
for %%w in (8) do (
 auto.exe "..\AST948Bench1231\Baseline\03-hard" %%w 5 01 FW3Ast.dll >ResultsGen3D641\03-hard-%%w.csv 2>err.txt || exit /b 2
 echo 03-hard %%w OK
)
for %%w in (8) do (
 auto.exe "..\AST948Bench1231\Baseline\04-random" %%w 5 01 FW3Ast.dll >ResultsGen3D641\04-random-%%w.csv 2>err.txt || exit /b 2
 echo 04-random %%w OK
)
for %%w in (8) do (
 auto.exe "libraries" %%w 5 01 FW3Ast.dll >ResultsGen3D641\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (8) do (
 auto.exe "managed" %%w 5 01 FW3Ast.dll >ResultsGen3D641\managed-%%w.csv 2>err.txt || exit /b 2
 echo managed %%w OK
)
for %%w in (8) do (
 auto.exe "fonts" %%w 5 01 FW3Ast.dll >ResultsGen3D641\fonts-%%w.csv 2>err.txt || exit /b 2
 echo fonts %%w OK
)
exit /b 0
