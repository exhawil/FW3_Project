@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D696 || exit /b 1
for %%w in (20) do (
 histogram.exe "..\AST948Bench1231\Baseline\01-easy" %%w 1 0 FW3Ast.dll >ResultsGen3D696\01-easy-%%w.csv 2>err.txt || exit /b 2
 echo 01-easy %%w OK
)
for %%w in (20) do (
 histogram.exe "..\AST948Bench1231\Baseline\02-medium" %%w 1 0 FW3Ast.dll >ResultsGen3D696\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (20) do (
 histogram.exe "original" %%w 1 0 FW3Ast.dll >ResultsGen3D696\original-%%w.csv 2>err.txt || exit /b 2
 echo original %%w OK
)
for %%w in (20) do (
 histogram.exe "repository" %%w 1 0 FW3Ast.dll >ResultsGen3D696\repository-%%w.csv 2>err.txt || exit /b 2
 echo repository %%w OK
)
for %%w in (20) do (
 histogram.exe "libraries" %%w 1 0 FW3Ast.dll >ResultsGen3D696\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (20) do (
 histogram.exe "managed" %%w 1 0 FW3Ast.dll >ResultsGen3D696\managed-%%w.csv 2>err.txt || exit /b 2
 echo managed %%w OK
)
for %%w in (20) do (
 histogram.exe "inf" %%w 1 0 FW3Ast.dll >ResultsGen3D696\inf-%%w.csv 2>err.txt || exit /b 2
 echo inf %%w OK
)
for %%w in (20) do (
 histogram.exe "legacy32" %%w 1 0 FW3Ast.dll >ResultsGen3D696\legacy32-%%w.csv 2>err.txt || exit /b 2
 echo legacy32 %%w OK
)
for %%w in (20) do (
 histogram.exe "jumbo" %%w 1 0 FW3Ast.dll >ResultsGen3D696\jumbo-%%w.csv 2>err.txt || exit /b 2
 echo jumbo %%w OK
)
for %%w in (20) do (
 histogram.exe "raster" %%w 1 0 FW3Ast.dll >ResultsGen3D696\raster-%%w.csv 2>err.txt || exit /b 2
 echo raster %%w OK
)
exit /b 0
