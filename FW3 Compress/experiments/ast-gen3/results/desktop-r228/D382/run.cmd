@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D382 || exit /b 1
for %%s in (drivers managed) do for %%w in (1 20) do (
  paired.exe "%%s" %%w 4 10 FW3Ast.dll >ResultsGen3D382\%%s-%%w.csv 2>err.txt || exit /b 2
  echo %%s %%w OK
)

exit /b 0
