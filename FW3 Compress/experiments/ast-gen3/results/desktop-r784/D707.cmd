@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D707 || exit /b 1
for %%w in (20) do (
 paired.exe "..\AST948Bench1231\Baseline\04-random" %%w 10 01 FW3Ast.dll >ResultsGen3D707\04-random-%%w.csv 2>err.txt || exit /b 2
 echo 04-random %%w OK
)
for %%w in (20) do (
 paired.exe "..\AST948Bench1231\Baseline\03-hard" %%w 10 01 FW3Ast.dll >ResultsGen3D707\03-hard-%%w.csv 2>err.txt || exit /b 2
 echo 03-hard %%w OK
)
for %%w in (20) do (
 paired.exe "nls" %%w 10 01 FW3Ast.dll >ResultsGen3D707\nls-%%w.csv 2>err.txt || exit /b 2
 echo nls %%w OK
)
for %%w in (20) do (
 paired.exe "sysapps" %%w 10 01 FW3Ast.dll >ResultsGen3D707\sysapps-%%w.csv 2>err.txt || exit /b 2
 echo sysapps %%w OK
)
for %%w in (20) do (
 paired.exe "wow" %%w 10 01 FW3Ast.dll >ResultsGen3D707\wow-%%w.csv 2>err.txt || exit /b 2
 echo wow %%w OK
)
for %%w in (20) do (
 paired.exe "wide" %%w 10 01 FW3Ast.dll >ResultsGen3D707\wide-%%w.csv 2>err.txt || exit /b 2
 echo wide %%w OK
)
for %%w in (20) do (
 paired.exe "unseen" %%w 10 01 FW3Ast.dll >ResultsGen3D707\unseen-%%w.csv 2>err.txt || exit /b 2
 echo unseen %%w OK
)
for %%w in (20) do (
 paired.exe "late" %%w 10 01 FW3Ast.dll >ResultsGen3D707\late-%%w.csv 2>err.txt || exit /b 2
 echo late %%w OK
)
for %%w in (20) do (
 paired.exe "eng" %%w 10 01 FW3Ast.dll >ResultsGen3D707\eng-%%w.csv 2>err.txt || exit /b 2
 echo eng %%w OK
)
for %%w in (20) do (
 paired.exe "drivers" %%w 10 01 FW3Ast.dll >ResultsGen3D707\drivers-%%w.csv 2>err.txt || exit /b 2
 echo drivers %%w OK
)
for %%w in (20) do (
 paired.exe "fonts" %%w 10 01 FW3Ast.dll >ResultsGen3D707\fonts-%%w.csv 2>err.txt || exit /b 2
 echo fonts %%w OK
)
for %%w in (20) do (
 paired.exe "components" %%w 10 01 FW3Ast.dll >ResultsGen3D707\components-%%w.csv 2>err.txt || exit /b 2
 echo components %%w OK
)
for %%w in (20) do (
 paired.exe "legacy32" %%w 10 01 FW3Ast.dll >ResultsGen3D707\legacy32-%%w.csv 2>err.txt || exit /b 2
 echo legacy32 %%w OK
)
for %%w in (20) do (
 paired.exe "inf" %%w 10 01 FW3Ast.dll >ResultsGen3D707\inf-%%w.csv 2>err.txt || exit /b 2
 echo inf %%w OK
)
for %%w in (20) do (
 paired.exe "jumbo" %%w 10 01 FW3Ast.dll >ResultsGen3D707\jumbo-%%w.csv 2>err.txt || exit /b 2
 echo jumbo %%w OK
)
for %%w in (20) do (
 paired.exe "libraries" %%w 10 01 FW3Ast.dll >ResultsGen3D707\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (20) do (
 paired.exe "raster" %%w 10 01 FW3Ast.dll >ResultsGen3D707\raster-%%w.csv 2>err.txt || exit /b 2
 echo raster %%w OK
)
for %%w in (20) do (
 paired.exe "managed" %%w 10 01 FW3Ast.dll >ResultsGen3D707\managed-%%w.csv 2>err.txt || exit /b 2
 echo managed %%w OK
)
for %%w in (20) do (
 paired.exe "repository" %%w 10 01 FW3Ast.dll >ResultsGen3D707\repository-%%w.csv 2>err.txt || exit /b 2
 echo repository %%w OK
)
for %%w in (20) do (
 paired.exe "original" %%w 10 01 FW3Ast.dll >ResultsGen3D707\original-%%w.csv 2>err.txt || exit /b 2
 echo original %%w OK
)
for %%w in (20) do (
 paired.exe "..\AST948Bench1231\Baseline\02-medium" %%w 10 01 FW3Ast.dll >ResultsGen3D707\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (20) do (
 paired.exe "..\AST948Bench1231\Baseline\01-easy" %%w 10 01 FW3Ast.dll >ResultsGen3D707\01-easy-%%w.csv 2>err.txt || exit /b 2
 echo 01-easy %%w OK
)
for %%w in (20) do (
 paired.exe "programs" %%w 10 01 FW3Ast.dll >ResultsGen3D707\programs-%%w.csv 2>err.txt || exit /b 2
 echo programs %%w OK
)
for %%w in (20) do (
 paired.exe "wowexe" %%w 10 01 FW3Ast.dll >ResultsGen3D707\wowexe-%%w.csv 2>err.txt || exit /b 2
 echo wowexe %%w OK
)
for %%w in (20) do (
 paired.exe "holdout" %%w 10 01 FW3Ast.dll >ResultsGen3D707\holdout-%%w.csv 2>err.txt || exit /b 2
 echo holdout %%w OK
)
for %%w in (20) do (
 paired.exe "ttc" %%w 10 01 FW3Ast.dll >ResultsGen3D707\ttc-%%w.csv 2>err.txt || exit /b 2
 echo ttc %%w OK
)
for %%w in (20) do (
 paired.exe "mof" %%w 10 01 FW3Ast.dll >ResultsGen3D707\mof-%%w.csv 2>err.txt || exit /b 2
 echo mof %%w OK
)
for %%w in (20) do (
 paired.exe "locale" %%w 10 01 FW3Ast.dll >ResultsGen3D707\locale-%%w.csv 2>err.txt || exit /b 2
 echo locale %%w OK
)
for %%w in (20) do (
 paired.exe "images" %%w 10 01 FW3Ast.dll >ResultsGen3D707\images-%%w.csv 2>err.txt || exit /b 2
 echo images %%w OK
)
for %%w in (20) do (
 paired.exe "middle" %%w 10 01 FW3Ast.dll >ResultsGen3D707\middle-%%w.csv 2>err.txt || exit /b 2
 echo middle %%w OK
)
exit /b 0
