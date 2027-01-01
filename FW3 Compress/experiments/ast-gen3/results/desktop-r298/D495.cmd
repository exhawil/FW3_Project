@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D495 || exit /b 1
for %%w in (20 1) do (
 crossread.exe "policy16" %%w 3 01 FW3Ast.dll >ResultsGen3D495\policy16-%%w.csv 2>err.txt || exit /b 2
 echo policy16 %%w OK
)
for %%w in (20 1) do (
 crossread.exe "inf" %%w 3 01 FW3Ast.dll >ResultsGen3D495\inf-%%w.csv 2>err.txt || exit /b 2
 echo inf %%w OK
)
for %%w in (20 1) do (
 crossread.exe "longwords" %%w 3 01 FW3Ast.dll >ResultsGen3D495\longwords-%%w.csv 2>err.txt || exit /b 2
 echo longwords %%w OK
)
for %%w in (20 1) do (
 crossread.exe "xml" %%w 3 01 FW3Ast.dll >ResultsGen3D495\xml-%%w.csv 2>err.txt || exit /b 2
 echo xml %%w OK
)
exit /b 0
