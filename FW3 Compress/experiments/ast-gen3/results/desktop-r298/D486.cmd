@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D486 || exit /b 1
for %%w in (20) do (
 fast.exe "eng" %%w 7 0123456 FW3Ast.dll >ResultsGen3D486\eng-%%w.csv 2>err.txt || exit /b 2
 echo eng %%w OK
)
for %%w in (20) do (
 fast.exe "mof" %%w 7 0123456 FW3Ast.dll >ResultsGen3D486\mof-%%w.csv 2>err.txt || exit /b 2
 echo mof %%w OK
)
for %%w in (20) do (
 fast.exe "wide" %%w 7 0123456 FW3Ast.dll >ResultsGen3D486\wide-%%w.csv 2>err.txt || exit /b 2
 echo wide %%w OK
)
for %%w in (20) do (
 fast.exe "inf" %%w 7 0123456 FW3Ast.dll >ResultsGen3D486\inf-%%w.csv 2>err.txt || exit /b 2
 echo inf %%w OK
)
exit /b 0
