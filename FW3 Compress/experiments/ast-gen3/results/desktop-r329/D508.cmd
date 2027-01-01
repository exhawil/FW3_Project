@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D508 || exit /b 1
for %%w in (20 8 1) do (
 final.exe "kor" %%w 12 01 FW3Ast.dll >ResultsGen3D508\kor-%%w.csv 2>err.txt || exit /b 2
 echo kor %%w OK
)
for %%w in (20 8 1) do (
 final.exe "eng" %%w 12 01 FW3Ast.dll >ResultsGen3D508\eng-%%w.csv 2>err.txt || exit /b 2
 echo eng %%w OK
)
for %%w in (20 8 1) do (
 final.exe "mof" %%w 12 01 FW3Ast.dll >ResultsGen3D508\mof-%%w.csv 2>err.txt || exit /b 2
 echo mof %%w OK
)
for %%w in (20 8 1) do (
 final.exe "inf" %%w 12 01 FW3Ast.dll >ResultsGen3D508\inf-%%w.csv 2>err.txt || exit /b 2
 echo inf %%w OK
)
for %%w in (20 8 1) do (
 final.exe "wide" %%w 12 01 FW3Ast.dll >ResultsGen3D508\wide-%%w.csv 2>err.txt || exit /b 2
 echo wide %%w OK
)
for %%w in (20 8 1) do (
 final.exe "unseen" %%w 12 01 FW3Ast.dll >ResultsGen3D508\unseen-%%w.csv 2>err.txt || exit /b 2
 echo unseen %%w OK
)
for %%w in (20 8 1) do (
 final.exe "longwords" %%w 12 01 FW3Ast.dll >ResultsGen3D508\longwords-%%w.csv 2>err.txt || exit /b 2
 echo longwords %%w OK
)
exit /b 0
