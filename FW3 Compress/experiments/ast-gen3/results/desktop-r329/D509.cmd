@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D509 || exit /b 1
for %%w in (20 1) do (
 final.exe "dickens" %%w 8 10 FW3Ast.dll >ResultsGen3D509\dickens-%%w.csv 2>err.txt || exit /b 2
 echo dickens %%w OK
)
for %%w in (20 1) do (
 final.exe "webster" %%w 8 10 FW3Ast.dll >ResultsGen3D509\webster-%%w.csv 2>err.txt || exit /b 2
 echo webster %%w OK
)
for %%w in (20 1) do (
 final.exe "xml" %%w 8 10 FW3Ast.dll >ResultsGen3D509\xml-%%w.csv 2>err.txt || exit /b 2
 echo xml %%w OK
)
for %%w in (20 1) do (
 final.exe "reymont" %%w 8 10 FW3Ast.dll >ResultsGen3D509\reymont-%%w.csv 2>err.txt || exit /b 2
 echo reymont %%w OK
)
for %%w in (20 1) do (
 final.exe "original" %%w 8 10 FW3Ast.dll >ResultsGen3D509\original-%%w.csv 2>err.txt || exit /b 2
 echo original %%w OK
)
exit /b 0
