@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D642 || exit /b 1
for %%w in (20 1) do (
 legacy.exe "original" %%w 3 0 FW3Ast.dll >ResultsGen3D642\original-%%w-0.csv 2>err.txt || exit /b 2
 final.exe "original" %%w 3 1 FW3Ast.dll >ResultsGen3D642\original-%%w-1.csv 2>err.txt || exit /b 2
 echo original %%w OK
)
for %%w in (20 1) do (
 final.exe "..\AST948Bench1231\Baseline\02-medium" %%w 3 1 FW3Ast.dll >ResultsGen3D642\02-medium-%%w-1.csv 2>err.txt || exit /b 2
 legacy.exe "..\AST948Bench1231\Baseline\02-medium" %%w 3 0 FW3Ast.dll >ResultsGen3D642\02-medium-%%w-0.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (20 1) do (
 legacy.exe "..\AST948Bench1231\Baseline\03-hard" %%w 3 0 FW3Ast.dll >ResultsGen3D642\03-hard-%%w-0.csv 2>err.txt || exit /b 2
 final.exe "..\AST948Bench1231\Baseline\03-hard" %%w 3 1 FW3Ast.dll >ResultsGen3D642\03-hard-%%w-1.csv 2>err.txt || exit /b 2
 echo 03-hard %%w OK
)
for %%w in (20 1) do (
 final.exe "..\AST948Bench1231\Baseline\04-random" %%w 3 1 FW3Ast.dll >ResultsGen3D642\04-random-%%w-1.csv 2>err.txt || exit /b 2
 legacy.exe "..\AST948Bench1231\Baseline\04-random" %%w 3 0 FW3Ast.dll >ResultsGen3D642\04-random-%%w-0.csv 2>err.txt || exit /b 2
 echo 04-random %%w OK
)
for %%w in (20 1) do (
 legacy.exe "libraries" %%w 3 0 FW3Ast.dll >ResultsGen3D642\libraries-%%w-0.csv 2>err.txt || exit /b 2
 final.exe "libraries" %%w 3 1 FW3Ast.dll >ResultsGen3D642\libraries-%%w-1.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (20 1) do (
 final.exe "repository" %%w 3 1 FW3Ast.dll >ResultsGen3D642\repository-%%w-1.csv 2>err.txt || exit /b 2
 legacy.exe "repository" %%w 3 0 FW3Ast.dll >ResultsGen3D642\repository-%%w-0.csv 2>err.txt || exit /b 2
 echo repository %%w OK
)
exit /b 0
