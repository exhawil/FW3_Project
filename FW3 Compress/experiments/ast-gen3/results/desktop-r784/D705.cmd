@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D705 || exit /b 1
for %%w in (1) do (
 trial.exe "..\AST948Bench1231\Baseline\01-easy" %%w 3 0218 FW3Ast.dll >ResultsGen3D705\01-easy-%%w.csv 2>err.txt || exit /b 2
 echo 01-easy %%w OK
)
for %%w in (1) do (
 trial.exe "..\AST948Bench1231\Baseline\02-medium" %%w 3 0218 FW3Ast.dll >ResultsGen3D705\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (1) do (
 trial.exe "original" %%w 3 0218 FW3Ast.dll >ResultsGen3D705\original-%%w.csv 2>err.txt || exit /b 2
 echo original %%w OK
)
for %%w in (1) do (
 trial.exe "managed" %%w 3 0218 FW3Ast.dll >ResultsGen3D705\managed-%%w.csv 2>err.txt || exit /b 2
 echo managed %%w OK
)
exit /b 0
