@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D606 || exit /b 1
for %%w in (20) do (
 compare.exe "..\AST948Bench1231\Baseline\01-easy" %%w 4 10 FW3Ast.dll >ResultsGen3D606\01-easy-%%w.csv 2>err.txt || exit /b 2
 echo 01-easy %%w OK
)
for %%w in (20) do (
 compare.exe "..\AST948Bench1231\Baseline\03-hard" %%w 4 10 FW3Ast.dll >ResultsGen3D606\03-hard-%%w.csv 2>err.txt || exit /b 2
 echo 03-hard %%w OK
)
for %%w in (20) do (
 compare.exe "..\AST948Bench1231\Baseline\04-random" %%w 4 10 FW3Ast.dll >ResultsGen3D606\04-random-%%w.csv 2>err.txt || exit /b 2
 echo 04-random %%w OK
)
for %%w in (20) do (
 compare.exe "programs" %%w 4 10 FW3Ast.dll >ResultsGen3D606\programs-%%w.csv 2>err.txt || exit /b 2
 echo programs %%w OK
)
for %%w in (20) do (
 compare.exe "drivers" %%w 4 10 FW3Ast.dll >ResultsGen3D606\drivers-%%w.csv 2>err.txt || exit /b 2
 echo drivers %%w OK
)
for %%w in (20) do (
 compare.exe "fonts" %%w 4 10 FW3Ast.dll >ResultsGen3D606\fonts-%%w.csv 2>err.txt || exit /b 2
 echo fonts %%w OK
)
for %%w in (20) do (
 compare.exe "ttc" %%w 4 10 FW3Ast.dll >ResultsGen3D606\ttc-%%w.csv 2>err.txt || exit /b 2
 echo ttc %%w OK
)
for %%w in (20) do (
 compare.exe "nls" %%w 4 10 FW3Ast.dll >ResultsGen3D606\nls-%%w.csv 2>err.txt || exit /b 2
 echo nls %%w OK
)
for %%w in (20) do (
 compare.exe "late" %%w 4 10 FW3Ast.dll >ResultsGen3D606\late-%%w.csv 2>err.txt || exit /b 2
 echo late %%w OK
)
for %%w in (20) do (
 compare.exe "legacy32" %%w 4 10 FW3Ast.dll >ResultsGen3D606\legacy32-%%w.csv 2>err.txt || exit /b 2
 echo legacy32 %%w OK
)
for %%w in (20) do (
 compare.exe "locale" %%w 4 10 FW3Ast.dll >ResultsGen3D606\locale-%%w.csv 2>err.txt || exit /b 2
 echo locale %%w OK
)
for %%w in (20) do (
 compare.exe "inf" %%w 4 10 FW3Ast.dll >ResultsGen3D606\inf-%%w.csv 2>err.txt || exit /b 2
 echo inf %%w OK
)
for %%w in (20) do (
 compare.exe "wide" %%w 4 10 FW3Ast.dll >ResultsGen3D606\wide-%%w.csv 2>err.txt || exit /b 2
 echo wide %%w OK
)
for %%w in (20) do (
 compare.exe "mof" %%w 4 10 FW3Ast.dll >ResultsGen3D606\mof-%%w.csv 2>err.txt || exit /b 2
 echo mof %%w OK
)
for %%w in (20) do (
 compare.exe "eng" %%w 4 10 FW3Ast.dll >ResultsGen3D606\eng-%%w.csv 2>err.txt || exit /b 2
 echo eng %%w OK
)
for %%w in (20) do (
 compare.exe "kor" %%w 4 10 FW3Ast.dll >ResultsGen3D606\kor-%%w.csv 2>err.txt || exit /b 2
 echo kor %%w OK
)
for %%w in (20) do (
 compare.exe "unseen" %%w 4 10 FW3Ast.dll >ResultsGen3D606\unseen-%%w.csv 2>err.txt || exit /b 2
 echo unseen %%w OK
)
for %%w in (20) do (
 compare.exe "admx" %%w 4 10 FW3Ast.dll >ResultsGen3D606\admx-%%w.csv 2>err.txt || exit /b 2
 echo admx %%w OK
)
for %%w in (20) do (
 compare.exe "images" %%w 4 10 FW3Ast.dll >ResultsGen3D606\images-%%w.csv 2>err.txt || exit /b 2
 echo images %%w OK
)
for %%w in (20) do (
 compare.exe "middle" %%w 4 10 FW3Ast.dll >ResultsGen3D606\middle-%%w.csv 2>err.txt || exit /b 2
 echo middle %%w OK
)
for %%w in (20) do (
 compare.exe "holdout" %%w 4 10 FW3Ast.dll >ResultsGen3D606\holdout-%%w.csv 2>err.txt || exit /b 2
 echo holdout %%w OK
)
for %%w in (20) do (
 compare.exe "raster" %%w 4 10 FW3Ast.dll >ResultsGen3D606\raster-%%w.csv 2>err.txt || exit /b 2
 echo raster %%w OK
)
exit /b 0
