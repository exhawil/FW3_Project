@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D591 || exit /b 1
for %%w in (20) do (
 chosen.exe "walk" %%w 8 10 FW3Ast.dll >ResultsGen3D591\walk-%%w.csv 2>err.txt || exit /b 2
 echo walk %%w OK
)
for %%w in (20) do (
 chosen.exe "steps" %%w 8 10 FW3Ast.dll >ResultsGen3D591\steps-%%w.csv 2>err.txt || exit /b 2
 echo steps %%w OK
)
for %%w in (20) do (
 chosen.exe "near" %%w 8 10 FW3Ast.dll >ResultsGen3D591\near-%%w.csv 2>err.txt || exit /b 2
 echo near %%w OK
)
for %%w in (20) do (
 chosen.exe "slopes" %%w 8 10 FW3Ast.dll >ResultsGen3D591\slopes-%%w.csv 2>err.txt || exit /b 2
 echo slopes %%w OK
)
for %%w in (20) do (
 chosen.exe "sprite" %%w 8 10 FW3Ast.dll >ResultsGen3D591\sprite-%%w.csv 2>err.txt || exit /b 2
 echo sprite %%w OK
)
for %%w in (20) do (
 chosen.exe "audio" %%w 8 10 FW3Ast.dll >ResultsGen3D591\audio-%%w.csv 2>err.txt || exit /b 2
 echo audio %%w OK
)
for %%w in (20) do (
 chosen.exe "gray" %%w 8 10 FW3Ast.dll >ResultsGen3D591\gray-%%w.csv 2>err.txt || exit /b 2
 echo gray %%w OK
)
for %%w in (20) do (
 chosen.exe "random32" %%w 8 10 FW3Ast.dll >ResultsGen3D591\random32-%%w.csv 2>err.txt || exit /b 2
 echo random32 %%w OK
)
for %%w in (20) do (
 chosen.exe "index" %%w 8 10 FW3Ast.dll >ResultsGen3D591\index-%%w.csv 2>err.txt || exit /b 2
 echo index %%w OK
)
for %%w in (20) do (
 chosen.exe "sparse" %%w 8 10 FW3Ast.dll >ResultsGen3D591\sparse-%%w.csv 2>err.txt || exit /b 2
 echo sparse %%w OK
)
exit /b 0
