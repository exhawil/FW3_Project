@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D537 || exit /b 1
for %%w in (20) do (
 chosen.exe "..\AST948Bench1231\Baseline\01-easy" %%w 4 10 FW3Ast.dll >ResultsGen3D537\01-easy-%%w.csv 2>err.txt || exit /b 2
 echo 01-easy %%w OK
)
for %%w in (20) do (
 chosen.exe "..\AST948Bench1231\Baseline\03-hard" %%w 4 10 FW3Ast.dll >ResultsGen3D537\03-hard-%%w.csv 2>err.txt || exit /b 2
 echo 03-hard %%w OK
)
for %%w in (20) do (
 chosen.exe "..\AST948Bench1231\Baseline\04-random" %%w 4 10 FW3Ast.dll >ResultsGen3D537\04-random-%%w.csv 2>err.txt || exit /b 2
 echo 04-random %%w OK
)
for %%w in (20) do (
 chosen.exe "original" %%w 4 10 FW3Ast.dll >ResultsGen3D537\original-%%w.csv 2>err.txt || exit /b 2
 echo original %%w OK
)
for %%w in (20) do (
 chosen.exe "libraries" %%w 4 10 FW3Ast.dll >ResultsGen3D537\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (20) do (
 chosen.exe "managed" %%w 4 10 FW3Ast.dll >ResultsGen3D537\managed-%%w.csv 2>err.txt || exit /b 2
 echo managed %%w OK
)
for %%w in (20) do (
 chosen.exe "programs" %%w 4 10 FW3Ast.dll >ResultsGen3D537\programs-%%w.csv 2>err.txt || exit /b 2
 echo programs %%w OK
)
for %%w in (20) do (
 chosen.exe "drivers" %%w 4 10 FW3Ast.dll >ResultsGen3D537\drivers-%%w.csv 2>err.txt || exit /b 2
 echo drivers %%w OK
)
for %%w in (20) do (
 chosen.exe "wow" %%w 4 10 FW3Ast.dll >ResultsGen3D537\wow-%%w.csv 2>err.txt || exit /b 2
 echo wow %%w OK
)
for %%w in (20) do (
 chosen.exe "late" %%w 4 10 FW3Ast.dll >ResultsGen3D537\late-%%w.csv 2>err.txt || exit /b 2
 echo late %%w OK
)
for %%w in (20) do (
 chosen.exe "inf" %%w 4 10 FW3Ast.dll >ResultsGen3D537\inf-%%w.csv 2>err.txt || exit /b 2
 echo inf %%w OK
)
for %%w in (20) do (
 chosen.exe "wide" %%w 4 10 FW3Ast.dll >ResultsGen3D537\wide-%%w.csv 2>err.txt || exit /b 2
 echo wide %%w OK
)
for %%w in (20) do (
 chosen.exe "mof" %%w 4 10 FW3Ast.dll >ResultsGen3D537\mof-%%w.csv 2>err.txt || exit /b 2
 echo mof %%w OK
)
for %%w in (20) do (
 chosen.exe "eng" %%w 4 10 FW3Ast.dll >ResultsGen3D537\eng-%%w.csv 2>err.txt || exit /b 2
 echo eng %%w OK
)
for %%w in (20) do (
 chosen.exe "kor" %%w 4 10 FW3Ast.dll >ResultsGen3D537\kor-%%w.csv 2>err.txt || exit /b 2
 echo kor %%w OK
)
for %%w in (20) do (
 chosen.exe "unseen" %%w 4 10 FW3Ast.dll >ResultsGen3D537\unseen-%%w.csv 2>err.txt || exit /b 2
 echo unseen %%w OK
)
for %%w in (20) do (
 chosen.exe "images" %%w 4 10 FW3Ast.dll >ResultsGen3D537\images-%%w.csv 2>err.txt || exit /b 2
 echo images %%w OK
)
for %%w in (20) do (
 chosen.exe "holdout" %%w 4 10 FW3Ast.dll >ResultsGen3D537\holdout-%%w.csv 2>err.txt || exit /b 2
 echo holdout %%w OK
)
for %%w in (20) do (
 chosen.exe "fonts" %%w 4 10 FW3Ast.dll >ResultsGen3D537\fonts-%%w.csv 2>err.txt || exit /b 2
 echo fonts %%w OK
)
for %%w in (20) do (
 chosen.exe "ttc" %%w 4 10 FW3Ast.dll >ResultsGen3D537\ttc-%%w.csv 2>err.txt || exit /b 2
 echo ttc %%w OK
)
for %%w in (20) do (
 chosen.exe "admx" %%w 4 10 FW3Ast.dll >ResultsGen3D537\admx-%%w.csv 2>err.txt || exit /b 2
 echo admx %%w OK
)
for %%w in (20) do (
 chosen.exe "nls" %%w 4 10 FW3Ast.dll >ResultsGen3D537\nls-%%w.csv 2>err.txt || exit /b 2
 echo nls %%w OK
)
exit /b 0
