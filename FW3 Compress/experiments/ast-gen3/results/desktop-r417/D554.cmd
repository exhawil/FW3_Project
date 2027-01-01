@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D554 || exit /b 1
for %%w in (20) do (
 selected.exe "..\AST948Bench1231\Baseline\01-easy" %%w 4 10 FW3Ast.dll >ResultsGen3D554\01-easy-%%w.csv 2>err.txt || exit /b 2
 echo 01-easy %%w OK
)
for %%w in (20) do (
 selected.exe "..\AST948Bench1231\Baseline\03-hard" %%w 4 10 FW3Ast.dll >ResultsGen3D554\03-hard-%%w.csv 2>err.txt || exit /b 2
 echo 03-hard %%w OK
)
for %%w in (20) do (
 selected.exe "..\AST948Bench1231\Baseline\04-random" %%w 4 10 FW3Ast.dll >ResultsGen3D554\04-random-%%w.csv 2>err.txt || exit /b 2
 echo 04-random %%w OK
)
for %%w in (20) do (
 selected.exe "original" %%w 4 10 FW3Ast.dll >ResultsGen3D554\original-%%w.csv 2>err.txt || exit /b 2
 echo original %%w OK
)
for %%w in (20) do (
 selected.exe "programs" %%w 4 10 FW3Ast.dll >ResultsGen3D554\programs-%%w.csv 2>err.txt || exit /b 2
 echo programs %%w OK
)
for %%w in (20) do (
 selected.exe "drivers" %%w 4 10 FW3Ast.dll >ResultsGen3D554\drivers-%%w.csv 2>err.txt || exit /b 2
 echo drivers %%w OK
)
for %%w in (20) do (
 selected.exe "wow" %%w 4 10 FW3Ast.dll >ResultsGen3D554\wow-%%w.csv 2>err.txt || exit /b 2
 echo wow %%w OK
)
for %%w in (20) do (
 selected.exe "late" %%w 4 10 FW3Ast.dll >ResultsGen3D554\late-%%w.csv 2>err.txt || exit /b 2
 echo late %%w OK
)
for %%w in (20) do (
 selected.exe "inf" %%w 4 10 FW3Ast.dll >ResultsGen3D554\inf-%%w.csv 2>err.txt || exit /b 2
 echo inf %%w OK
)
for %%w in (20) do (
 selected.exe "wide" %%w 4 10 FW3Ast.dll >ResultsGen3D554\wide-%%w.csv 2>err.txt || exit /b 2
 echo wide %%w OK
)
for %%w in (20) do (
 selected.exe "mof" %%w 4 10 FW3Ast.dll >ResultsGen3D554\mof-%%w.csv 2>err.txt || exit /b 2
 echo mof %%w OK
)
for %%w in (20) do (
 selected.exe "eng" %%w 4 10 FW3Ast.dll >ResultsGen3D554\eng-%%w.csv 2>err.txt || exit /b 2
 echo eng %%w OK
)
for %%w in (20) do (
 selected.exe "kor" %%w 4 10 FW3Ast.dll >ResultsGen3D554\kor-%%w.csv 2>err.txt || exit /b 2
 echo kor %%w OK
)
for %%w in (20) do (
 selected.exe "unseen" %%w 4 10 FW3Ast.dll >ResultsGen3D554\unseen-%%w.csv 2>err.txt || exit /b 2
 echo unseen %%w OK
)
for %%w in (20) do (
 selected.exe "images" %%w 4 10 FW3Ast.dll >ResultsGen3D554\images-%%w.csv 2>err.txt || exit /b 2
 echo images %%w OK
)
for %%w in (20) do (
 selected.exe "holdout" %%w 4 10 FW3Ast.dll >ResultsGen3D554\holdout-%%w.csv 2>err.txt || exit /b 2
 echo holdout %%w OK
)
for %%w in (20) do (
 selected.exe "fonts" %%w 4 10 FW3Ast.dll >ResultsGen3D554\fonts-%%w.csv 2>err.txt || exit /b 2
 echo fonts %%w OK
)
for %%w in (20) do (
 selected.exe "ttc" %%w 4 10 FW3Ast.dll >ResultsGen3D554\ttc-%%w.csv 2>err.txt || exit /b 2
 echo ttc %%w OK
)
for %%w in (20) do (
 selected.exe "admx" %%w 4 10 FW3Ast.dll >ResultsGen3D554\admx-%%w.csv 2>err.txt || exit /b 2
 echo admx %%w OK
)
for %%w in (20) do (
 selected.exe "nls" %%w 4 10 FW3Ast.dll >ResultsGen3D554\nls-%%w.csv 2>err.txt || exit /b 2
 echo nls %%w OK
)
exit /b 0
