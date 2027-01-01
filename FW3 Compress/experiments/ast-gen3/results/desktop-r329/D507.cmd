@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D507 || exit /b 1
for %%w in (20) do (
 gate.exe "longwords" %%w 5 01234 FW3Ast.dll >ResultsGen3D507\longwords-%%w.csv 2>err.txt || exit /b 2
 echo longwords %%w OK
)
for %%w in (20) do (
 gate.exe "inf" %%w 5 01234 FW3Ast.dll >ResultsGen3D507\inf-%%w.csv 2>err.txt || exit /b 2
 echo inf %%w OK
)
for %%w in (20) do (
 gate.exe "wide" %%w 5 01234 FW3Ast.dll >ResultsGen3D507\wide-%%w.csv 2>err.txt || exit /b 2
 echo wide %%w OK
)
for %%w in (20) do (
 gate.exe "eng" %%w 5 01234 FW3Ast.dll >ResultsGen3D507\eng-%%w.csv 2>err.txt || exit /b 2
 echo eng %%w OK
)
for %%w in (20) do (
 gate.exe "mof" %%w 5 01234 FW3Ast.dll >ResultsGen3D507\mof-%%w.csv 2>err.txt || exit /b 2
 echo mof %%w OK
)
for %%w in (20) do (
 gate.exe "unseen" %%w 5 01234 FW3Ast.dll >ResultsGen3D507\unseen-%%w.csv 2>err.txt || exit /b 2
 echo unseen %%w OK
)
exit /b 0
