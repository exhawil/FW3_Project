@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D456 || exit /b 1
for %%w in (20) do (
 final.exe "wow" %%w 12 01 FW3Ast.dll >ResultsGen3D456\wow-%%w.csv 2>err.txt || exit /b 2
 echo wow %%w OK
)
for %%w in (20) do (
 final.exe "late" %%w 12 01 FW3Ast.dll >ResultsGen3D456\late-%%w.csv 2>err.txt || exit /b 2
 echo late %%w OK
)
for %%w in (20) do (
 final.exe "managed" %%w 12 01 FW3Ast.dll >ResultsGen3D456\managed-%%w.csv 2>err.txt || exit /b 2
 echo managed %%w OK
)
for %%w in (20) do (
 final.exe "..\AST948Bench1231\Baseline\01-easy" %%w 12 01 FW3Ast.dll >ResultsGen3D456\01-easy-%%w.csv 2>err.txt || exit /b 2
 echo 01-easy %%w OK
)
for %%w in (20) do (
 final.exe "..\AST948Bench1231\Baseline\02-medium" %%w 12 01 FW3Ast.dll >ResultsGen3D456\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (20) do (
 final.exe "libraries" %%w 12 01 FW3Ast.dll >ResultsGen3D456\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (20) do (
 final.exe "..\AST948Bench1231\Baseline\03-hard" %%w 12 01 FW3Ast.dll >ResultsGen3D456\03-hard-%%w.csv 2>err.txt || exit /b 2
 echo 03-hard %%w OK
)
for %%w in (20) do (
 final.exe "..\AST948Bench1231\Baseline\04-random" %%w 12 01 FW3Ast.dll >ResultsGen3D456\04-random-%%w.csv 2>err.txt || exit /b 2
 echo 04-random %%w OK
)
exit /b 0
