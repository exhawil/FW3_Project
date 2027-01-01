@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D513 || exit /b 1
for %%w in (20 8 1) do (
 even.exe "unseen" %%w 14 10 FW3Ast.dll >ResultsGen3D513\unseen-%%w.csv 2>err.txt || exit /b 2
 echo unseen %%w OK
)
for %%w in (20 8 1) do (
 even.exe "kor" %%w 14 10 FW3Ast.dll >ResultsGen3D513\kor-%%w.csv 2>err.txt || exit /b 2
 echo kor %%w OK
)
for %%w in (20 8 1) do (
 even.exe "eng" %%w 14 10 FW3Ast.dll >ResultsGen3D513\eng-%%w.csv 2>err.txt || exit /b 2
 echo eng %%w OK
)
for %%w in (20 8 1) do (
 even.exe "mof" %%w 14 10 FW3Ast.dll >ResultsGen3D513\mof-%%w.csv 2>err.txt || exit /b 2
 echo mof %%w OK
)
for %%w in (20 8 1) do (
 even.exe "wide" %%w 14 10 FW3Ast.dll >ResultsGen3D513\wide-%%w.csv 2>err.txt || exit /b 2
 echo wide %%w OK
)
for %%w in (20 8 1) do (
 even.exe "inf" %%w 14 10 FW3Ast.dll >ResultsGen3D513\inf-%%w.csv 2>err.txt || exit /b 2
 echo inf %%w OK
)
for %%w in (20 8 1) do (
 even.exe "longwords" %%w 14 10 FW3Ast.dll >ResultsGen3D513\longwords-%%w.csv 2>err.txt || exit /b 2
 echo longwords %%w OK
)
exit /b 0
