@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D502 || exit /b 1
for %%w in (20 1) do (
 forward.exe "inf" %%w 6 012345 FW3Ast.dll >ResultsGen3D502\inf-%%w.csv 2>err.txt || exit /b 2
 echo inf %%w OK
)
for %%w in (20 1) do (
 forward.exe "wide" %%w 6 012345 FW3Ast.dll >ResultsGen3D502\wide-%%w.csv 2>err.txt || exit /b 2
 echo wide %%w OK
)
for %%w in (20 1) do (
 forward.exe "mof" %%w 6 012345 FW3Ast.dll >ResultsGen3D502\mof-%%w.csv 2>err.txt || exit /b 2
 echo mof %%w OK
)
for %%w in (20 1) do (
 forward.exe "eng" %%w 6 012345 FW3Ast.dll >ResultsGen3D502\eng-%%w.csv 2>err.txt || exit /b 2
 echo eng %%w OK
)
for %%w in (20 1) do (
 forward.exe "unseen" %%w 6 012345 FW3Ast.dll >ResultsGen3D502\unseen-%%w.csv 2>err.txt || exit /b 2
 echo unseen %%w OK
)
exit /b 0
