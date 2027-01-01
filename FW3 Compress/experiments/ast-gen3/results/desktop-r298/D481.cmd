@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D481 || exit /b 1
for %%w in (20 1) do (
 words.exe "inf" %%w 5 01234 FW3Ast.dll >ResultsGen3D481\inf-%%w.csv 2>err.txt || exit /b 2
 echo inf %%w OK
)
for %%w in (20 1) do (
 words.exe "mof" %%w 5 01234 FW3Ast.dll >ResultsGen3D481\mof-%%w.csv 2>err.txt || exit /b 2
 echo mof %%w OK
)
exit /b 0
