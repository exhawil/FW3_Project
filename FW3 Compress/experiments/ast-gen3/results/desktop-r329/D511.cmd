@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D511 || exit /b 1
for %%w in (20) do (
 waves.exe "webster" %%w 12 01 FW3Ast.dll >ResultsGen3D511\webster-%%w.csv 2>err.txt || exit /b 2
 echo webster %%w OK
)
for %%w in (20) do (
 waves.exe "inf" %%w 12 01 FW3Ast.dll >ResultsGen3D511\inf-%%w.csv 2>err.txt || exit /b 2
 echo inf %%w OK
)
for %%w in (20) do (
 waves.exe "wide" %%w 12 01 FW3Ast.dll >ResultsGen3D511\wide-%%w.csv 2>err.txt || exit /b 2
 echo wide %%w OK
)
for %%w in (20) do (
 waves.exe "longwords" %%w 12 01 FW3Ast.dll >ResultsGen3D511\longwords-%%w.csv 2>err.txt || exit /b 2
 echo longwords %%w OK
)
exit /b 0
