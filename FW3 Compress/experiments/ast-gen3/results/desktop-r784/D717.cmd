@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D717 || exit /b 1
for %%w in (20) do (
 comboall.exe "..\AST948Bench1231\Baseline\01-easy" %%w 6 10 FW3Ast.dll >ResultsGen3D717\01-easy-%%w.csv 2>err.txt || exit /b 2
 echo 01-easy %%w OK
)
for %%w in (20) do (
 comboall.exe "..\AST948Bench1231\Baseline\02-medium" %%w 6 10 FW3Ast.dll >ResultsGen3D717\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (20) do (
 comboall.exe "..\AST948Bench1231\Baseline\03-hard" %%w 6 10 FW3Ast.dll >ResultsGen3D717\03-hard-%%w.csv 2>err.txt || exit /b 2
 echo 03-hard %%w OK
)
for %%w in (20) do (
 comboall.exe "..\AST948Bench1231\Baseline\04-random" %%w 6 10 FW3Ast.dll >ResultsGen3D717\04-random-%%w.csv 2>err.txt || exit /b 2
 echo 04-random %%w OK
)
for %%w in (20) do (
 comboall.exe "original" %%w 6 10 FW3Ast.dll >ResultsGen3D717\original-%%w.csv 2>err.txt || exit /b 2
 echo original %%w OK
)
for %%w in (20) do (
 comboall.exe "repository" %%w 6 10 FW3Ast.dll >ResultsGen3D717\repository-%%w.csv 2>err.txt || exit /b 2
 echo repository %%w OK
)
for %%w in (20) do (
 comboall.exe "managed" %%w 6 10 FW3Ast.dll >ResultsGen3D717\managed-%%w.csv 2>err.txt || exit /b 2
 echo managed %%w OK
)
for %%w in (20) do (
 comboall.exe "drivers" %%w 6 10 FW3Ast.dll >ResultsGen3D717\drivers-%%w.csv 2>err.txt || exit /b 2
 echo drivers %%w OK
)
for %%w in (20) do (
 comboall.exe "raster" %%w 6 10 FW3Ast.dll >ResultsGen3D717\raster-%%w.csv 2>err.txt || exit /b 2
 echo raster %%w OK
)
for %%w in (20) do (
 comboall.exe "components" %%w 6 10 FW3Ast.dll >ResultsGen3D717\components-%%w.csv 2>err.txt || exit /b 2
 echo components %%w OK
)
exit /b 0
