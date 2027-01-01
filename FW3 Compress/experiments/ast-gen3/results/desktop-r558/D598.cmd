@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D598 || exit /b 1
for %%w in (20) do (
 owned.exe "ttc" %%w 1 0246789 FW3Ast.dll >ResultsGen3D598\ttc-%%w.csv 2>err.txt || exit /b 2
 echo ttc %%w OK
)
for %%w in (20) do (
 owned.exe "nls" %%w 1 0246789 FW3Ast.dll >ResultsGen3D598\nls-%%w.csv 2>err.txt || exit /b 2
 echo nls %%w OK
)
for %%w in (20) do (
 owned.exe "drivers" %%w 1 0246789 FW3Ast.dll >ResultsGen3D598\drivers-%%w.csv 2>err.txt || exit /b 2
 echo drivers %%w OK
)
for %%w in (20) do (
 owned.exe "components" %%w 1 0246789 FW3Ast.dll >ResultsGen3D598\components-%%w.csv 2>err.txt || exit /b 2
 echo components %%w OK
)
for %%w in (20) do (
 owned.exe "locale" %%w 1 0246789 FW3Ast.dll >ResultsGen3D598\locale-%%w.csv 2>err.txt || exit /b 2
 echo locale %%w OK
)
for %%w in (20) do (
 owned.exe "legacy32" %%w 1 0246789 FW3Ast.dll >ResultsGen3D598\legacy32-%%w.csv 2>err.txt || exit /b 2
 echo legacy32 %%w OK
)
for %%w in (20) do (
 owned.exe "wow" %%w 1 0246789 FW3Ast.dll >ResultsGen3D598\wow-%%w.csv 2>err.txt || exit /b 2
 echo wow %%w OK
)
for %%w in (20) do (
 owned.exe "late" %%w 1 0246789 FW3Ast.dll >ResultsGen3D598\late-%%w.csv 2>err.txt || exit /b 2
 echo late %%w OK
)
for %%w in (20) do (
 owned.exe "..\AST948Bench1231\Baseline\01-easy" %%w 1 0246789 FW3Ast.dll >ResultsGen3D598\01-easy-%%w.csv 2>err.txt || exit /b 2
 echo 01-easy %%w OK
)
for %%w in (20) do (
 owned.exe "..\AST948Bench1231\Baseline\03-hard" %%w 1 0246789 FW3Ast.dll >ResultsGen3D598\03-hard-%%w.csv 2>err.txt || exit /b 2
 echo 03-hard %%w OK
)
exit /b 0
