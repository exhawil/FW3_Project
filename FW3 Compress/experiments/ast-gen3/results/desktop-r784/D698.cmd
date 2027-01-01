@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D698 || exit /b 1
for %%w in (20) do (
 trial.exe "..\AST948Bench1231\Baseline\01-easy" %%w 6 012345678 FW3Ast.dll >ResultsGen3D698\01-easy-%%w.csv 2>err.txt || exit /b 2
 echo 01-easy %%w OK
)
for %%w in (20) do (
 trial.exe "..\AST948Bench1231\Baseline\02-medium" %%w 6 012345678 FW3Ast.dll >ResultsGen3D698\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (20) do (
 trial.exe "original" %%w 6 012345678 FW3Ast.dll >ResultsGen3D698\original-%%w.csv 2>err.txt || exit /b 2
 echo original %%w OK
)
for %%w in (20) do (
 trial.exe "repository" %%w 6 012345678 FW3Ast.dll >ResultsGen3D698\repository-%%w.csv 2>err.txt || exit /b 2
 echo repository %%w OK
)
for %%w in (20) do (
 trial.exe "managed" %%w 6 012345678 FW3Ast.dll >ResultsGen3D698\managed-%%w.csv 2>err.txt || exit /b 2
 echo managed %%w OK
)
for %%w in (20) do (
 trial.exe "raster" %%w 6 012345678 FW3Ast.dll >ResultsGen3D698\raster-%%w.csv 2>err.txt || exit /b 2
 echo raster %%w OK
)
exit /b 0
