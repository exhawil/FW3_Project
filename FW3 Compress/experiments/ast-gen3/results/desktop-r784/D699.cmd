@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D699 || exit /b 1
for %%w in (1) do (
 trial.exe "..\AST948Bench1231\Baseline\01-easy" %%w 4 0851 FW3Ast.dll >ResultsGen3D699\01-easy-%%w.csv 2>err.txt || exit /b 2
 echo 01-easy %%w OK
)
for %%w in (1) do (
 trial.exe "..\AST948Bench1231\Baseline\02-medium" %%w 4 0851 FW3Ast.dll >ResultsGen3D699\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (1) do (
 trial.exe "original" %%w 4 0851 FW3Ast.dll >ResultsGen3D699\original-%%w.csv 2>err.txt || exit /b 2
 echo original %%w OK
)
for %%w in (1) do (
 trial.exe "repository" %%w 4 0851 FW3Ast.dll >ResultsGen3D699\repository-%%w.csv 2>err.txt || exit /b 2
 echo repository %%w OK
)
for %%w in (1) do (
 trial.exe "managed" %%w 4 0851 FW3Ast.dll >ResultsGen3D699\managed-%%w.csv 2>err.txt || exit /b 2
 echo managed %%w OK
)
for %%w in (1) do (
 trial.exe "raster" %%w 4 0851 FW3Ast.dll >ResultsGen3D699\raster-%%w.csv 2>err.txt || exit /b 2
 echo raster %%w OK
)
exit /b 0
