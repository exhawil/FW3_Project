@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D714 || exit /b 1
for %%w in (20) do (
 combo.exe "..\AST948Bench1231\Baseline\04-random" %%w 8 01 FW3Ast.dll >ResultsGen3D714\04-random-%%w.csv 2>err.txt || exit /b 2
 echo 04-random %%w OK
)
for %%w in (20) do (
 combo.exe "..\AST948Bench1231\Baseline\03-hard" %%w 8 01 FW3Ast.dll >ResultsGen3D714\03-hard-%%w.csv 2>err.txt || exit /b 2
 echo 03-hard %%w OK
)
for %%w in (20) do (
 combo.exe "nls" %%w 8 01 FW3Ast.dll >ResultsGen3D714\nls-%%w.csv 2>err.txt || exit /b 2
 echo nls %%w OK
)
for %%w in (20) do (
 combo.exe "sysapps" %%w 8 01 FW3Ast.dll >ResultsGen3D714\sysapps-%%w.csv 2>err.txt || exit /b 2
 echo sysapps %%w OK
)
for %%w in (20) do (
 combo.exe "wow" %%w 8 01 FW3Ast.dll >ResultsGen3D714\wow-%%w.csv 2>err.txt || exit /b 2
 echo wow %%w OK
)
for %%w in (20) do (
 combo.exe "wide" %%w 8 01 FW3Ast.dll >ResultsGen3D714\wide-%%w.csv 2>err.txt || exit /b 2
 echo wide %%w OK
)
for %%w in (20) do (
 combo.exe "unseen" %%w 8 01 FW3Ast.dll >ResultsGen3D714\unseen-%%w.csv 2>err.txt || exit /b 2
 echo unseen %%w OK
)
for %%w in (20) do (
 combo.exe "late" %%w 8 01 FW3Ast.dll >ResultsGen3D714\late-%%w.csv 2>err.txt || exit /b 2
 echo late %%w OK
)
for %%w in (20) do (
 combo.exe "eng" %%w 8 01 FW3Ast.dll >ResultsGen3D714\eng-%%w.csv 2>err.txt || exit /b 2
 echo eng %%w OK
)
for %%w in (20) do (
 combo.exe "drivers" %%w 8 01 FW3Ast.dll >ResultsGen3D714\drivers-%%w.csv 2>err.txt || exit /b 2
 echo drivers %%w OK
)
for %%w in (20) do (
 combo.exe "fonts" %%w 8 01 FW3Ast.dll >ResultsGen3D714\fonts-%%w.csv 2>err.txt || exit /b 2
 echo fonts %%w OK
)
for %%w in (20) do (
 combo.exe "components" %%w 8 01 FW3Ast.dll >ResultsGen3D714\components-%%w.csv 2>err.txt || exit /b 2
 echo components %%w OK
)
for %%w in (20) do (
 combo.exe "legacy32" %%w 8 01 FW3Ast.dll >ResultsGen3D714\legacy32-%%w.csv 2>err.txt || exit /b 2
 echo legacy32 %%w OK
)
for %%w in (20) do (
 combo.exe "inf" %%w 8 01 FW3Ast.dll >ResultsGen3D714\inf-%%w.csv 2>err.txt || exit /b 2
 echo inf %%w OK
)
for %%w in (20) do (
 combo.exe "jumbo" %%w 8 01 FW3Ast.dll >ResultsGen3D714\jumbo-%%w.csv 2>err.txt || exit /b 2
 echo jumbo %%w OK
)
for %%w in (20) do (
 combo.exe "libraries" %%w 8 01 FW3Ast.dll >ResultsGen3D714\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (20) do (
 combo.exe "raster" %%w 8 01 FW3Ast.dll >ResultsGen3D714\raster-%%w.csv 2>err.txt || exit /b 2
 echo raster %%w OK
)
for %%w in (20) do (
 combo.exe "managed" %%w 8 01 FW3Ast.dll >ResultsGen3D714\managed-%%w.csv 2>err.txt || exit /b 2
 echo managed %%w OK
)
for %%w in (20) do (
 combo.exe "repository" %%w 8 01 FW3Ast.dll >ResultsGen3D714\repository-%%w.csv 2>err.txt || exit /b 2
 echo repository %%w OK
)
for %%w in (20) do (
 combo.exe "original" %%w 8 01 FW3Ast.dll >ResultsGen3D714\original-%%w.csv 2>err.txt || exit /b 2
 echo original %%w OK
)
for %%w in (20) do (
 combo.exe "..\AST948Bench1231\Baseline\02-medium" %%w 8 01 FW3Ast.dll >ResultsGen3D714\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (20) do (
 combo.exe "..\AST948Bench1231\Baseline\01-easy" %%w 8 01 FW3Ast.dll >ResultsGen3D714\01-easy-%%w.csv 2>err.txt || exit /b 2
 echo 01-easy %%w OK
)
for %%w in (20) do (
 combo.exe "programs" %%w 8 01 FW3Ast.dll >ResultsGen3D714\programs-%%w.csv 2>err.txt || exit /b 2
 echo programs %%w OK
)
for %%w in (20) do (
 combo.exe "wowexe" %%w 8 01 FW3Ast.dll >ResultsGen3D714\wowexe-%%w.csv 2>err.txt || exit /b 2
 echo wowexe %%w OK
)
for %%w in (20) do (
 combo.exe "holdout" %%w 8 01 FW3Ast.dll >ResultsGen3D714\holdout-%%w.csv 2>err.txt || exit /b 2
 echo holdout %%w OK
)
for %%w in (20) do (
 combo.exe "ttc" %%w 8 01 FW3Ast.dll >ResultsGen3D714\ttc-%%w.csv 2>err.txt || exit /b 2
 echo ttc %%w OK
)
for %%w in (20) do (
 combo.exe "mof" %%w 8 01 FW3Ast.dll >ResultsGen3D714\mof-%%w.csv 2>err.txt || exit /b 2
 echo mof %%w OK
)
for %%w in (20) do (
 combo.exe "locale" %%w 8 01 FW3Ast.dll >ResultsGen3D714\locale-%%w.csv 2>err.txt || exit /b 2
 echo locale %%w OK
)
for %%w in (20) do (
 combo.exe "images" %%w 8 01 FW3Ast.dll >ResultsGen3D714\images-%%w.csv 2>err.txt || exit /b 2
 echo images %%w OK
)
for %%w in (20) do (
 combo.exe "middle" %%w 8 01 FW3Ast.dll >ResultsGen3D714\middle-%%w.csv 2>err.txt || exit /b 2
 echo middle %%w OK
)
for %%w in (20) do (
 combo.exe "winexe" %%w 8 01 FW3Ast.dll >ResultsGen3D714\winexe-%%w.csv 2>err.txt || exit /b 2
 echo winexe %%w OK
)
exit /b 0
