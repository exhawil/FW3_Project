@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D516 || exit /b 1
for %%w in (20 1) do (
 reader.exe "inf" %%w 2 01 FW3Ast.dll >ResultsGen3D516\inf-%%w.csv 2>err.txt || exit /b 2
 echo inf %%w OK
)
for %%w in (20 1) do (
 reader.exe "webster" %%w 2 01 FW3Ast.dll >ResultsGen3D516\webster-%%w.csv 2>err.txt || exit /b 2
 echo webster %%w OK
)
for %%w in (20 1) do (
 reader.exe "wide" %%w 2 01 FW3Ast.dll >ResultsGen3D516\wide-%%w.csv 2>err.txt || exit /b 2
 echo wide %%w OK
)
for %%w in (20 1) do (
 reader.exe "longwords" %%w 2 01 FW3Ast.dll >ResultsGen3D516\longwords-%%w.csv 2>err.txt || exit /b 2
 echo longwords %%w OK
)
exit /b 0
