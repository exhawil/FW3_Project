@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D519 || exit /b 1
for %%w in (20 8 1) do (
 selected.exe "inf" %%w 12 01 FW3Ast.dll >ResultsGen3D519\inf-%%w.csv 2>err.txt || exit /b 2
 echo inf %%w OK
)
for %%w in (20 8 1) do (
 selected.exe "wide" %%w 12 01 FW3Ast.dll >ResultsGen3D519\wide-%%w.csv 2>err.txt || exit /b 2
 echo wide %%w OK
)
for %%w in (20 8 1) do (
 selected.exe "mof" %%w 12 01 FW3Ast.dll >ResultsGen3D519\mof-%%w.csv 2>err.txt || exit /b 2
 echo mof %%w OK
)
for %%w in (20 8 1) do (
 selected.exe "eng" %%w 12 01 FW3Ast.dll >ResultsGen3D519\eng-%%w.csv 2>err.txt || exit /b 2
 echo eng %%w OK
)
for %%w in (20 8 1) do (
 selected.exe "kor" %%w 12 01 FW3Ast.dll >ResultsGen3D519\kor-%%w.csv 2>err.txt || exit /b 2
 echo kor %%w OK
)
for %%w in (20 8 1) do (
 selected.exe "unseen" %%w 12 01 FW3Ast.dll >ResultsGen3D519\unseen-%%w.csv 2>err.txt || exit /b 2
 echo unseen %%w OK
)
for %%w in (20 8 1) do (
 selected.exe "longwords" %%w 12 01 FW3Ast.dll >ResultsGen3D519\longwords-%%w.csv 2>err.txt || exit /b 2
 echo longwords %%w OK
)
exit /b 0
