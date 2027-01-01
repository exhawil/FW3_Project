@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D487 || exit /b 1
for %%w in (20) do (
 trace.exe "inf" %%w 6 021 FW3Ast.dll >ResultsGen3D487\inf-%%w.csv 2>err.txt || exit /b 2
 powershell -NoProfile -Command "Copy-Item -LiteralPath inf-times.csv -Destination ResultsGen3D487" || exit /b 2
 echo inf %%w OK
)
for %%w in (20) do (
 trace.exe "wide" %%w 6 021 FW3Ast.dll >ResultsGen3D487\wide-%%w.csv 2>err.txt || exit /b 2
 powershell -NoProfile -Command "Copy-Item -LiteralPath wide-times.csv -Destination ResultsGen3D487" || exit /b 2
 echo wide %%w OK
)
for %%w in (20) do (
 trace.exe "mof" %%w 6 021 FW3Ast.dll >ResultsGen3D487\mof-%%w.csv 2>err.txt || exit /b 2
 powershell -NoProfile -Command "Copy-Item -LiteralPath mof-times.csv -Destination ResultsGen3D487" || exit /b 2
 echo mof %%w OK
)
exit /b 0
