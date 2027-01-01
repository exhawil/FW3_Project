@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D622 || exit /b 1
for %%w in (20) do (
 probe.exe "original" %%w 1 0 FW3Ast.dll >ResultsGen3D622\original-%%w.csv 2>err.txt || exit /b 2
 echo original %%w OK
)
for %%w in (20) do (
 probe.exe "..\AST948Bench1231\Baseline\01-easy" %%w 1 0 FW3Ast.dll >ResultsGen3D622\01-easy-%%w.csv 2>err.txt || exit /b 2
 echo 01-easy %%w OK
)
for %%w in (20) do (
 probe.exe "..\AST948Bench1231\Baseline\02-medium" %%w 1 0 FW3Ast.dll >ResultsGen3D622\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (20) do (
 probe.exe "..\AST948Bench1231\Baseline\03-hard" %%w 1 0 FW3Ast.dll >ResultsGen3D622\03-hard-%%w.csv 2>err.txt || exit /b 2
 echo 03-hard %%w OK
)
for %%w in (20) do (
 probe.exe "..\AST948Bench1231\Baseline\04-random" %%w 1 0 FW3Ast.dll >ResultsGen3D622\04-random-%%w.csv 2>err.txt || exit /b 2
 echo 04-random %%w OK
)
for %%w in (20) do (
 probe.exe "libraries" %%w 1 0 FW3Ast.dll >ResultsGen3D622\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (20) do (
 probe.exe "managed" %%w 1 0 FW3Ast.dll >ResultsGen3D622\managed-%%w.csv 2>err.txt || exit /b 2
 echo managed %%w OK
)
for %%w in (20) do (
 probe.exe "fonts" %%w 1 0 FW3Ast.dll >ResultsGen3D622\fonts-%%w.csv 2>err.txt || exit /b 2
 echo fonts %%w OK
)
for %%w in (20) do (
 probe.exe "images" %%w 1 0 FW3Ast.dll >ResultsGen3D622\images-%%w.csv 2>err.txt || exit /b 2
 echo images %%w OK
)
for %%w in (20) do (
 probe.exe "components" %%w 1 0 FW3Ast.dll >ResultsGen3D622\components-%%w.csv 2>err.txt || exit /b 2
 echo components %%w OK
)
for %%w in (20) do (
 probe.exe "wow" %%w 1 0 FW3Ast.dll >ResultsGen3D622\wow-%%w.csv 2>err.txt || exit /b 2
 echo wow %%w OK
)
for %%w in (20) do (
 probe.exe "programs" %%w 1 0 FW3Ast.dll >ResultsGen3D622\programs-%%w.csv 2>err.txt || exit /b 2
 echo programs %%w OK
)
for %%w in (20) do (
 probe.exe "drivers" %%w 1 0 FW3Ast.dll >ResultsGen3D622\drivers-%%w.csv 2>err.txt || exit /b 2
 echo drivers %%w OK
)
for %%w in (20) do (
 probe.exe "late" %%w 1 0 FW3Ast.dll >ResultsGen3D622\late-%%w.csv 2>err.txt || exit /b 2
 echo late %%w OK
)
for %%w in (20) do (
 probe.exe "legacy32" %%w 1 0 FW3Ast.dll >ResultsGen3D622\legacy32-%%w.csv 2>err.txt || exit /b 2
 echo legacy32 %%w OK
)
for %%w in (20) do (
 probe.exe "jumbo" %%w 1 0 FW3Ast.dll >ResultsGen3D622\jumbo-%%w.csv 2>err.txt || exit /b 2
 echo jumbo %%w OK
)
for %%w in (20) do (
 probe.exe "repository" %%w 1 0 FW3Ast.dll >ResultsGen3D622\repository-%%w.csv 2>err.txt || exit /b 2
 echo repository %%w OK
)
for %%w in (20) do (
 probe.exe "inf" %%w 1 0 FW3Ast.dll >ResultsGen3D622\inf-%%w.csv 2>err.txt || exit /b 2
 echo inf %%w OK
)
for %%w in (20) do (
 probe.exe "raster" %%w 1 0 FW3Ast.dll >ResultsGen3D622\raster-%%w.csv 2>err.txt || exit /b 2
 echo raster %%w OK
)
for %%w in (20) do (
 probe.exe "ttc" %%w 1 0 FW3Ast.dll >ResultsGen3D622\ttc-%%w.csv 2>err.txt || exit /b 2
 echo ttc %%w OK
)
exit /b 0
