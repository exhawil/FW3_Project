@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D504 || exit /b 1
for %%w in (20 8 1) do (
 candidate.exe "inf" %%w 12 10 FW3Ast.dll >ResultsGen3D504\inf-%%w.csv 2>err.txt || exit /b 2
 echo inf %%w OK
)
for %%w in (20 8 1) do (
 candidate.exe "wide" %%w 12 10 FW3Ast.dll >ResultsGen3D504\wide-%%w.csv 2>err.txt || exit /b 2
 echo wide %%w OK
)
for %%w in (20 8 1) do (
 candidate.exe "eng" %%w 12 10 FW3Ast.dll >ResultsGen3D504\eng-%%w.csv 2>err.txt || exit /b 2
 echo eng %%w OK
)
for %%w in (20 8 1) do (
 candidate.exe "mof" %%w 12 10 FW3Ast.dll >ResultsGen3D504\mof-%%w.csv 2>err.txt || exit /b 2
 echo mof %%w OK
)
for %%w in (20 8 1) do (
 candidate.exe "kor" %%w 12 10 FW3Ast.dll >ResultsGen3D504\kor-%%w.csv 2>err.txt || exit /b 2
 echo kor %%w OK
)
for %%w in (20 8 1) do (
 candidate.exe "unseen" %%w 12 10 FW3Ast.dll >ResultsGen3D504\unseen-%%w.csv 2>err.txt || exit /b 2
 echo unseen %%w OK
)
exit /b 0
