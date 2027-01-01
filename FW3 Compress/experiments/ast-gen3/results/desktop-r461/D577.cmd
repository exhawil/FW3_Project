@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D577 || exit /b 1
for %%w in (20) do (
 compact.exe "..\AST948Bench1231\Baseline\01-easy" %%w 4 10 FW3Ast.dll >ResultsGen3D577\01-easy-%%w.csv 2>err.txt || exit /b 2
 echo 01-easy %%w OK
)
for %%w in (20) do (
 compact.exe "..\AST948Bench1231\Baseline\02-medium" %%w 4 10 FW3Ast.dll >ResultsGen3D577\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (20) do (
 compact.exe "..\AST948Bench1231\Baseline\03-hard" %%w 4 10 FW3Ast.dll >ResultsGen3D577\03-hard-%%w.csv 2>err.txt || exit /b 2
 echo 03-hard %%w OK
)
for %%w in (20) do (
 compact.exe "..\AST948Bench1231\Baseline\04-random" %%w 4 10 FW3Ast.dll >ResultsGen3D577\04-random-%%w.csv 2>err.txt || exit /b 2
 echo 04-random %%w OK
)
for %%w in (20) do (
 compact.exe "inverted" %%w 4 10 FW3Ast.dll >ResultsGen3D577\inverted-%%w.csv 2>err.txt || exit /b 2
 echo inverted %%w OK
)
for %%w in (20) do (
 compact.exe "libraries" %%w 4 10 FW3Ast.dll >ResultsGen3D577\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (20) do (
 compact.exe "managed" %%w 4 10 FW3Ast.dll >ResultsGen3D577\managed-%%w.csv 2>err.txt || exit /b 2
 echo managed %%w OK
)
for %%w in (20) do (
 compact.exe "drivers" %%w 4 10 FW3Ast.dll >ResultsGen3D577\drivers-%%w.csv 2>err.txt || exit /b 2
 echo drivers %%w OK
)
for %%w in (20) do (
 compact.exe "wow" %%w 4 10 FW3Ast.dll >ResultsGen3D577\wow-%%w.csv 2>err.txt || exit /b 2
 echo wow %%w OK
)
for %%w in (20) do (
 compact.exe "late" %%w 4 10 FW3Ast.dll >ResultsGen3D577\late-%%w.csv 2>err.txt || exit /b 2
 echo late %%w OK
)
for %%w in (20) do (
 compact.exe "inf" %%w 4 10 FW3Ast.dll >ResultsGen3D577\inf-%%w.csv 2>err.txt || exit /b 2
 echo inf %%w OK
)
for %%w in (20) do (
 compact.exe "wide" %%w 4 10 FW3Ast.dll >ResultsGen3D577\wide-%%w.csv 2>err.txt || exit /b 2
 echo wide %%w OK
)
for %%w in (20) do (
 compact.exe "mof" %%w 4 10 FW3Ast.dll >ResultsGen3D577\mof-%%w.csv 2>err.txt || exit /b 2
 echo mof %%w OK
)
for %%w in (20) do (
 compact.exe "eng" %%w 4 10 FW3Ast.dll >ResultsGen3D577\eng-%%w.csv 2>err.txt || exit /b 2
 echo eng %%w OK
)
for %%w in (20) do (
 compact.exe "kor" %%w 4 10 FW3Ast.dll >ResultsGen3D577\kor-%%w.csv 2>err.txt || exit /b 2
 echo kor %%w OK
)
for %%w in (20) do (
 compact.exe "unseen" %%w 4 10 FW3Ast.dll >ResultsGen3D577\unseen-%%w.csv 2>err.txt || exit /b 2
 echo unseen %%w OK
)
for %%w in (20) do (
 compact.exe "ttc" %%w 4 10 FW3Ast.dll >ResultsGen3D577\ttc-%%w.csv 2>err.txt || exit /b 2
 echo ttc %%w OK
)
for %%w in (20) do (
 compact.exe "admx" %%w 4 10 FW3Ast.dll >ResultsGen3D577\admx-%%w.csv 2>err.txt || exit /b 2
 echo admx %%w OK
)
for %%w in (20) do (
 compact.exe "nls" %%w 4 10 FW3Ast.dll >ResultsGen3D577\nls-%%w.csv 2>err.txt || exit /b 2
 echo nls %%w OK
)
exit /b 0
