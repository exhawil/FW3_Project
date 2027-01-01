@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D700 || exit /b 1
for %%w in (20) do (
 trial.exe "..\AST948Bench1231\Baseline\01-easy" %%w 6 087654321 FW3Ast.dll >ResultsGen3D700\01-easy-%%w.csv 2>err.txt || exit /b 2
 echo 01-easy %%w OK
)
for %%w in (20) do (
 trial.exe "..\AST948Bench1231\Baseline\02-medium" %%w 6 087654321 FW3Ast.dll >ResultsGen3D700\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (20) do (
 trial.exe "original" %%w 6 087654321 FW3Ast.dll >ResultsGen3D700\original-%%w.csv 2>err.txt || exit /b 2
 echo original %%w OK
)
for %%w in (20) do (
 trial.exe "repository" %%w 6 087654321 FW3Ast.dll >ResultsGen3D700\repository-%%w.csv 2>err.txt || exit /b 2
 echo repository %%w OK
)
for %%w in (20) do (
 trial.exe "managed" %%w 6 087654321 FW3Ast.dll >ResultsGen3D700\managed-%%w.csv 2>err.txt || exit /b 2
 echo managed %%w OK
)
for %%w in (20) do (
 trial.exe "raster" %%w 6 087654321 FW3Ast.dll >ResultsGen3D700\raster-%%w.csv 2>err.txt || exit /b 2
 echo raster %%w OK
)
exit /b 0
