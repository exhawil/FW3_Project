@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D677 || exit /b 1
for %%w in (20) do (
 cross.exe "framework" %%w 10 01 FW3Ast.dll >ResultsGen3D677\framework-%%w.csv 2>err.txt || exit /b 2
 echo framework %%w OK
)
for %%w in (20) do (
 cross.exe "packages" %%w 10 01 FW3Ast.dll >ResultsGen3D677\packages-%%w.csv 2>err.txt || exit /b 2
 echo packages %%w OK
)
for %%w in (20) do (
 cross.exe "native" %%w 10 01 FW3Ast.dll >ResultsGen3D677\native-%%w.csv 2>err.txt || exit /b 2
 echo native %%w OK
)
for %%w in (20) do (
 cross.exe "resources" %%w 10 01 FW3Ast.dll >ResultsGen3D677\resources-%%w.csv 2>err.txt || exit /b 2
 echo resources %%w OK
)
for %%w in (20) do (
 cross.exe "clr32" %%w 10 01 FW3Ast.dll >ResultsGen3D677\clr32-%%w.csv 2>err.txt || exit /b 2
 echo clr32 %%w OK
)
exit /b 0
