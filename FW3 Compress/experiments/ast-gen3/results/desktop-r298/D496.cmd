@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D496 || exit /b 1
for %%w in (20 1) do (
 xmlread.exe "xml" %%w 3 01 FW3Ast.dll >ResultsGen3D496\xml-%%w.csv 2>err.txt || exit /b 2
 echo xml %%w OK
)
exit /b 0
