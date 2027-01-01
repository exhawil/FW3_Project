@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D500 || exit /b 1
for %%w in (20) do (
 side.exe "inf" %%w 7 0123456 FW3Ast.dll >ResultsGen3D500\inf-%%w.csv 2>err.txt || exit /b 2
 echo inf %%w OK
)
for %%w in (20) do (
 side.exe "wide" %%w 7 0123456 FW3Ast.dll >ResultsGen3D500\wide-%%w.csv 2>err.txt || exit /b 2
 echo wide %%w OK
)
for %%w in (20) do (
 side.exe "eng" %%w 7 0123456 FW3Ast.dll >ResultsGen3D500\eng-%%w.csv 2>err.txt || exit /b 2
 echo eng %%w OK
)
for %%w in (20) do (
 side.exe "mof" %%w 7 0123456 FW3Ast.dll >ResultsGen3D500\mof-%%w.csv 2>err.txt || exit /b 2
 echo mof %%w OK
)
for %%w in (20) do (
 side.exe "unseen" %%w 7 0123456 FW3Ast.dll >ResultsGen3D500\unseen-%%w.csv 2>err.txt || exit /b 2
 echo unseen %%w OK
)
exit /b 0
