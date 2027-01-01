@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D476 || exit /b 1
for %%w in (20 1) do (
 select.exe "random32" %%w 5 10 FW3Ast.dll >ResultsGen3D476\random32-%%w.csv 2>err.txt || exit /b 2
 echo random32 %%w OK
)
for %%w in (20 1) do (
 select.exe "walk" %%w 5 10 FW3Ast.dll >ResultsGen3D476\walk-%%w.csv 2>err.txt || exit /b 2
 echo walk %%w OK
)
for %%w in (20 1) do (
 select.exe "sparse" %%w 5 10 FW3Ast.dll >ResultsGen3D476\sparse-%%w.csv 2>err.txt || exit /b 2
 echo sparse %%w OK
)
for %%w in (20 1) do (
 select.exe "gray" %%w 5 10 FW3Ast.dll >ResultsGen3D476\gray-%%w.csv 2>err.txt || exit /b 2
 echo gray %%w OK
)
for %%w in (20 1) do (
 select.exe "sprite" %%w 5 10 FW3Ast.dll >ResultsGen3D476\sprite-%%w.csv 2>err.txt || exit /b 2
 echo sprite %%w OK
)
for %%w in (20 1) do (
 select.exe "audio" %%w 5 10 FW3Ast.dll >ResultsGen3D476\audio-%%w.csv 2>err.txt || exit /b 2
 echo audio %%w OK
)
for %%w in (20 1) do (
 select.exe "index" %%w 5 10 FW3Ast.dll >ResultsGen3D476\index-%%w.csv 2>err.txt || exit /b 2
 echo index %%w OK
)
for %%w in (20 1) do (
 select.exe "images" %%w 5 10 FW3Ast.dll >ResultsGen3D476\images-%%w.csv 2>err.txt || exit /b 2
 echo images %%w OK
)
for %%w in (20 1) do (
 select.exe "holdout" %%w 5 10 FW3Ast.dll >ResultsGen3D476\holdout-%%w.csv 2>err.txt || exit /b 2
 echo holdout %%w OK
)
exit /b 0
