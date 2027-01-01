@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D385 || exit /b 1
for %%s in (drivers managed libraries programs) do for %%w in (20) do (
  adaptive.exe "%%s" %%w 6 10 FW3Ast.dll >ResultsGen3D385\%%s-%%w.csv 2>err.txt || exit /b 2
  echo %%s %%w OK
)

exit /b 0
