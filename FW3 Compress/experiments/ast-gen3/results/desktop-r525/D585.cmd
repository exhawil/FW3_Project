@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D585 || exit /b 1
for %%w in (20) do (
 tiny.exe "steps" %%w 6 012 FW3Ast.dll >ResultsGen3D585\steps-%%w.csv 2>err.txt || exit /b 2
 echo steps %%w OK
)
for %%w in (20) do (
 tiny.exe "near" %%w 6 012 FW3Ast.dll >ResultsGen3D585\near-%%w.csv 2>err.txt || exit /b 2
 echo near %%w OK
)
for %%w in (20) do (
 tiny.exe "slopes" %%w 6 012 FW3Ast.dll >ResultsGen3D585\slopes-%%w.csv 2>err.txt || exit /b 2
 echo slopes %%w OK
)
for %%w in (20) do (
 tiny.exe "walk" %%w 6 012 FW3Ast.dll >ResultsGen3D585\walk-%%w.csv 2>err.txt || exit /b 2
 echo walk %%w OK
)
for %%w in (20) do (
 tiny.exe "raster" %%w 6 012 FW3Ast.dll >ResultsGen3D585\raster-%%w.csv 2>err.txt || exit /b 2
 echo raster %%w OK
)
for %%w in (20) do (
 tiny.exe "images" %%w 6 012 FW3Ast.dll >ResultsGen3D585\images-%%w.csv 2>err.txt || exit /b 2
 echo images %%w OK
)
exit /b 0
