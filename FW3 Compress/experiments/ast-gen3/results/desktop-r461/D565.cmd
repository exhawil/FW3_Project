@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D565 || exit /b 1
for %%w in (20) do (
 trace.exe "programs" %%w 4 0 FW3Ast.dll >ResultsGen3D565\programs-%%w.csv 2>err.txt || exit /b 2
 echo programs %%w OK
)
for %%w in (20) do (
 trace.exe "fonts" %%w 4 0 FW3Ast.dll >ResultsGen3D565\fonts-%%w.csv 2>err.txt || exit /b 2
 echo fonts %%w OK
)
for %%w in (20) do (
 trace.exe "images" %%w 4 0 FW3Ast.dll >ResultsGen3D565\images-%%w.csv 2>err.txt || exit /b 2
 echo images %%w OK
)
for %%w in (20) do (
 trace.exe "holdout" %%w 4 0 FW3Ast.dll >ResultsGen3D565\holdout-%%w.csv 2>err.txt || exit /b 2
 echo holdout %%w OK
)
for %%w in (20) do (
 trace.exe "wow" %%w 4 0 FW3Ast.dll >ResultsGen3D565\wow-%%w.csv 2>err.txt || exit /b 2
 echo wow %%w OK
)
for %%w in (20) do (
 trace.exe "late" %%w 4 0 FW3Ast.dll >ResultsGen3D565\late-%%w.csv 2>err.txt || exit /b 2
 echo late %%w OK
)
for %%w in (20) do (
 trace.exe "ttc" %%w 4 0 FW3Ast.dll >ResultsGen3D565\ttc-%%w.csv 2>err.txt || exit /b 2
 echo ttc %%w OK
)
for %%w in (20) do (
 trace.exe "rotated" %%w 4 0 FW3Ast.dll >ResultsGen3D565\rotated-%%w.csv 2>err.txt || exit /b 2
 echo rotated %%w OK
)
exit /b 0
