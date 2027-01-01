@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D640 || exit /b 1
for %%w in (20) do (
 auto.exe "original" %%w 8 10 FW3Ast.dll >ResultsGen3D640\original-%%w.csv 2>err.txt || exit /b 2
 echo original %%w OK
)
for %%w in (20) do (
 auto.exe "..\AST948Bench1231\Baseline\01-easy" %%w 8 10 FW3Ast.dll >ResultsGen3D640\01-easy-%%w.csv 2>err.txt || exit /b 2
 echo 01-easy %%w OK
)
for %%w in (20) do (
 auto.exe "..\AST948Bench1231\Baseline\02-medium" %%w 8 10 FW3Ast.dll >ResultsGen3D640\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (20) do (
 auto.exe "..\AST948Bench1231\Baseline\03-hard" %%w 8 10 FW3Ast.dll >ResultsGen3D640\03-hard-%%w.csv 2>err.txt || exit /b 2
 echo 03-hard %%w OK
)
for %%w in (20) do (
 auto.exe "..\AST948Bench1231\Baseline\04-random" %%w 8 10 FW3Ast.dll >ResultsGen3D640\04-random-%%w.csv 2>err.txt || exit /b 2
 echo 04-random %%w OK
)
for %%w in (20) do (
 auto.exe "libraries" %%w 8 10 FW3Ast.dll >ResultsGen3D640\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (20) do (
 auto.exe "fonts" %%w 8 10 FW3Ast.dll >ResultsGen3D640\fonts-%%w.csv 2>err.txt || exit /b 2
 echo fonts %%w OK
)
for %%w in (20) do (
 auto.exe "managed" %%w 8 10 FW3Ast.dll >ResultsGen3D640\managed-%%w.csv 2>err.txt || exit /b 2
 echo managed %%w OK
)
for %%w in (20) do (
 auto.exe "admx" %%w 8 10 FW3Ast.dll >ResultsGen3D640\admx-%%w.csv 2>err.txt || exit /b 2
 echo admx %%w OK
)
for %%w in (20) do (
 auto.exe "components" %%w 8 10 FW3Ast.dll >ResultsGen3D640\components-%%w.csv 2>err.txt || exit /b 2
 echo components %%w OK
)
for %%w in (20) do (
 auto.exe "drivers" %%w 8 10 FW3Ast.dll >ResultsGen3D640\drivers-%%w.csv 2>err.txt || exit /b 2
 echo drivers %%w OK
)
for %%w in (20) do (
 auto.exe "eng" %%w 8 10 FW3Ast.dll >ResultsGen3D640\eng-%%w.csv 2>err.txt || exit /b 2
 echo eng %%w OK
)
for %%w in (20) do (
 auto.exe "holdout" %%w 8 10 FW3Ast.dll >ResultsGen3D640\holdout-%%w.csv 2>err.txt || exit /b 2
 echo holdout %%w OK
)
for %%w in (20) do (
 auto.exe "images" %%w 8 10 FW3Ast.dll >ResultsGen3D640\images-%%w.csv 2>err.txt || exit /b 2
 echo images %%w OK
)
for %%w in (20) do (
 auto.exe "inf" %%w 8 10 FW3Ast.dll >ResultsGen3D640\inf-%%w.csv 2>err.txt || exit /b 2
 echo inf %%w OK
)
for %%w in (20) do (
 auto.exe "jumbo" %%w 8 10 FW3Ast.dll >ResultsGen3D640\jumbo-%%w.csv 2>err.txt || exit /b 2
 echo jumbo %%w OK
)
for %%w in (20) do (
 auto.exe "kor" %%w 8 10 FW3Ast.dll >ResultsGen3D640\kor-%%w.csv 2>err.txt || exit /b 2
 echo kor %%w OK
)
for %%w in (20) do (
 auto.exe "late" %%w 8 10 FW3Ast.dll >ResultsGen3D640\late-%%w.csv 2>err.txt || exit /b 2
 echo late %%w OK
)
for %%w in (20) do (
 auto.exe "legacy32" %%w 8 10 FW3Ast.dll >ResultsGen3D640\legacy32-%%w.csv 2>err.txt || exit /b 2
 echo legacy32 %%w OK
)
for %%w in (20) do (
 auto.exe "locale" %%w 8 10 FW3Ast.dll >ResultsGen3D640\locale-%%w.csv 2>err.txt || exit /b 2
 echo locale %%w OK
)
for %%w in (20) do (
 auto.exe "middle" %%w 8 10 FW3Ast.dll >ResultsGen3D640\middle-%%w.csv 2>err.txt || exit /b 2
 echo middle %%w OK
)
for %%w in (20) do (
 auto.exe "mof" %%w 8 10 FW3Ast.dll >ResultsGen3D640\mof-%%w.csv 2>err.txt || exit /b 2
 echo mof %%w OK
)
for %%w in (20) do (
 auto.exe "nls" %%w 8 10 FW3Ast.dll >ResultsGen3D640\nls-%%w.csv 2>err.txt || exit /b 2
 echo nls %%w OK
)
for %%w in (20) do (
 auto.exe "programs" %%w 8 10 FW3Ast.dll >ResultsGen3D640\programs-%%w.csv 2>err.txt || exit /b 2
 echo programs %%w OK
)
for %%w in (20) do (
 auto.exe "raster" %%w 8 10 FW3Ast.dll >ResultsGen3D640\raster-%%w.csv 2>err.txt || exit /b 2
 echo raster %%w OK
)
for %%w in (20) do (
 auto.exe "repository" %%w 8 10 FW3Ast.dll >ResultsGen3D640\repository-%%w.csv 2>err.txt || exit /b 2
 echo repository %%w OK
)
for %%w in (20) do (
 auto.exe "ttc" %%w 8 10 FW3Ast.dll >ResultsGen3D640\ttc-%%w.csv 2>err.txt || exit /b 2
 echo ttc %%w OK
)
for %%w in (20) do (
 auto.exe "unseen" %%w 8 10 FW3Ast.dll >ResultsGen3D640\unseen-%%w.csv 2>err.txt || exit /b 2
 echo unseen %%w OK
)
for %%w in (20) do (
 auto.exe "wide" %%w 8 10 FW3Ast.dll >ResultsGen3D640\wide-%%w.csv 2>err.txt || exit /b 2
 echo wide %%w OK
)
for %%w in (20) do (
 auto.exe "wow" %%w 8 10 FW3Ast.dll >ResultsGen3D640\wow-%%w.csv 2>err.txt || exit /b 2
 echo wow %%w OK
)
exit /b 0
