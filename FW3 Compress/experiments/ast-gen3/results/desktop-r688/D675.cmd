@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D675 || exit /b 1
for %%w in (20 1) do (
 legacy.exe "..\AST948Bench1231\Baseline\02-medium" %%w 4 0 FW3Ast.dll >ResultsGen3D675\02-medium-%%w-0.csv 2>err.txt || exit /b 2
 final.exe "..\AST948Bench1231\Baseline\02-medium" %%w 4 1 FW3Ast.dll >ResultsGen3D675\02-medium-%%w-1.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (20 1) do (
 final.exe "repository" %%w 4 1 FW3Ast.dll >ResultsGen3D675\repository-%%w-1.csv 2>err.txt || exit /b 2
 legacy.exe "repository" %%w 4 0 FW3Ast.dll >ResultsGen3D675\repository-%%w-0.csv 2>err.txt || exit /b 2
 echo repository %%w OK
)
for %%w in (20 1) do (
 legacy.exe "libraries" %%w 4 0 FW3Ast.dll >ResultsGen3D675\libraries-%%w-0.csv 2>err.txt || exit /b 2
 final.exe "libraries" %%w 4 1 FW3Ast.dll >ResultsGen3D675\libraries-%%w-1.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (20 1) do (
 final.exe "managed" %%w 4 1 FW3Ast.dll >ResultsGen3D675\managed-%%w-1.csv 2>err.txt || exit /b 2
 legacy.exe "managed" %%w 4 0 FW3Ast.dll >ResultsGen3D675\managed-%%w-0.csv 2>err.txt || exit /b 2
 echo managed %%w OK
)
for %%w in (20 1) do (
 legacy.exe "legacy32" %%w 4 0 FW3Ast.dll >ResultsGen3D675\legacy32-%%w-0.csv 2>err.txt || exit /b 2
 final.exe "legacy32" %%w 4 1 FW3Ast.dll >ResultsGen3D675\legacy32-%%w-1.csv 2>err.txt || exit /b 2
 echo legacy32 %%w OK
)
for %%w in (20 1) do (
 final.exe "jumbo" %%w 4 1 FW3Ast.dll >ResultsGen3D675\jumbo-%%w-1.csv 2>err.txt || exit /b 2
 legacy.exe "jumbo" %%w 4 0 FW3Ast.dll >ResultsGen3D675\jumbo-%%w-0.csv 2>err.txt || exit /b 2
 echo jumbo %%w OK
)
exit /b 0
