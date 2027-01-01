@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D656 || exit /b 1
for %%w in (20) do (
 extra.exe "native" %%w 8 10 FW3Ast.dll >ResultsGen3D656\native-%%w.csv 2>err.txt || exit /b 2
 echo native %%w OK
)
for %%w in (20) do (
 extra.exe "resources" %%w 8 10 FW3Ast.dll >ResultsGen3D656\resources-%%w.csv 2>err.txt || exit /b 2
 echo resources %%w OK
)
for %%w in (20) do (
 extra.exe "clr32" %%w 8 10 FW3Ast.dll >ResultsGen3D656\clr32-%%w.csv 2>err.txt || exit /b 2
 echo clr32 %%w OK
)
exit /b 0
