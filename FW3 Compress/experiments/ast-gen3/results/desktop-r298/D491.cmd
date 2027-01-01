@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D491 || exit /b 1
for %%w in (20 1 8) do (
 verify.exe "inf" %%w 12 01 FW3Ast.dll >ResultsGen3D491\inf-%%w.csv 2>err.txt || exit /b 2
 echo inf %%w OK
)
for %%w in (20 1 8) do (
 verify.exe "mof" %%w 12 01 FW3Ast.dll >ResultsGen3D491\mof-%%w.csv 2>err.txt || exit /b 2
 echo mof %%w OK
)
for %%w in (20 1 8) do (
 verify.exe "eng" %%w 12 01 FW3Ast.dll >ResultsGen3D491\eng-%%w.csv 2>err.txt || exit /b 2
 echo eng %%w OK
)
for %%w in (20 1 8) do (
 verify.exe "kor" %%w 12 01 FW3Ast.dll >ResultsGen3D491\kor-%%w.csv 2>err.txt || exit /b 2
 echo kor %%w OK
)
for %%w in (20 1 8) do (
 verify.exe "wide" %%w 12 01 FW3Ast.dll >ResultsGen3D491\wide-%%w.csv 2>err.txt || exit /b 2
 echo wide %%w OK
)
for %%w in (20 1 8) do (
 verify.exe "unseen" %%w 12 01 FW3Ast.dll >ResultsGen3D491\unseen-%%w.csv 2>err.txt || exit /b 2
 echo unseen %%w OK
)
exit /b 0
