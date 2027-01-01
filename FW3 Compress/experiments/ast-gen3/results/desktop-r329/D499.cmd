@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D499 || exit /b 1
for %%w in (20 1) do (
 patchwork.exe "inf" %%w 6 012345 FW3Ast.dll >ResultsGen3D499\inf-%%w.csv 2>err.txt || exit /b 2
 echo inf %%w OK
)
for %%w in (20 1) do (
 patchwork.exe "wide" %%w 6 012345 FW3Ast.dll >ResultsGen3D499\wide-%%w.csv 2>err.txt || exit /b 2
 echo wide %%w OK
)
for %%w in (20 1) do (
 patchwork.exe "mof" %%w 6 012345 FW3Ast.dll >ResultsGen3D499\mof-%%w.csv 2>err.txt || exit /b 2
 echo mof %%w OK
)
for %%w in (20 1) do (
 patchwork.exe "eng" %%w 6 012345 FW3Ast.dll >ResultsGen3D499\eng-%%w.csv 2>err.txt || exit /b 2
 echo eng %%w OK
)
for %%w in (20 1) do (
 patchwork.exe "unseen" %%w 6 012345 FW3Ast.dll >ResultsGen3D499\unseen-%%w.csv 2>err.txt || exit /b 2
 echo unseen %%w OK
)
exit /b 0
