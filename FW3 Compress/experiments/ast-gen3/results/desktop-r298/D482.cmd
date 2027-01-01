@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D482 || exit /b 1
for %%w in (20 1) do (
 words.exe "wide" %%w 5 04321 FW3Ast.dll >ResultsGen3D482\wide-%%w.csv 2>err.txt || exit /b 2
 echo wide %%w OK
)
for %%w in (20 1) do (
 words.exe "eng" %%w 5 04321 FW3Ast.dll >ResultsGen3D482\eng-%%w.csv 2>err.txt || exit /b 2
 echo eng %%w OK
)
exit /b 0
