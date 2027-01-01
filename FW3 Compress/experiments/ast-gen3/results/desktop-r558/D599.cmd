@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D599 || exit /b 1
for %%w in (20) do (
 trace.exe "libraries" %%w 1 2 FW3Ast.dll >ResultsGen3D599\libraries-%%w.csv 2>err.txt || exit /b 2
 echo libraries %%w OK
)
for %%w in (20) do (
 trace.exe "managed" %%w 1 2 FW3Ast.dll >ResultsGen3D599\managed-%%w.csv 2>err.txt || exit /b 2
 echo managed %%w OK
)
for %%w in (20) do (
 trace.exe "programs" %%w 1 2 FW3Ast.dll >ResultsGen3D599\programs-%%w.csv 2>err.txt || exit /b 2
 echo programs %%w OK
)
for %%w in (20) do (
 trace.exe "fonts" %%w 1 2 FW3Ast.dll >ResultsGen3D599\fonts-%%w.csv 2>err.txt || exit /b 2
 echo fonts %%w OK
)
for %%w in (20) do (
 trace.exe "original" %%w 1 2 FW3Ast.dll >ResultsGen3D599\original-%%w.csv 2>err.txt || exit /b 2
 echo original %%w OK
)
for %%w in (20) do (
 trace.exe "..\AST948Bench1231\Baseline\02-medium" %%w 1 2 FW3Ast.dll >ResultsGen3D599\02-medium-%%w.csv 2>err.txt || exit /b 2
 echo 02-medium %%w OK
)
for %%w in (20) do (
 trace.exe "wow" %%w 1 2 FW3Ast.dll >ResultsGen3D599\wow-%%w.csv 2>err.txt || exit /b 2
 echo wow %%w OK
)
for %%w in (20) do (
 trace.exe "late" %%w 1 2 FW3Ast.dll >ResultsGen3D599\late-%%w.csv 2>err.txt || exit /b 2
 echo late %%w OK
)
for %%w in (20) do (
 trace.exe "components" %%w 1 2 FW3Ast.dll >ResultsGen3D599\components-%%w.csv 2>err.txt || exit /b 2
 echo components %%w OK
)
for %%w in (20) do (
 trace.exe "drivers" %%w 1 2 FW3Ast.dll >ResultsGen3D599\drivers-%%w.csv 2>err.txt || exit /b 2
 echo drivers %%w OK
)
exit /b 0
