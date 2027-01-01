@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D541 || exit /b 1
chosen.exe ..\AST948Bench1231\Baseline\02-medium 20 2 0 FW3Ast.dll > ResultsGen3D541\02-medium-0.csv 2>err.txt || exit /b 2
chosen.exe ..\AST948Bench1231\Baseline\02-medium 20 2 1 FW3Ast.dll > ResultsGen3D541\02-medium-1.csv 2>err.txt || exit /b 2
chosen.exe history 20 2 0 FW3Ast.dll > ResultsGen3D541\history-0.csv 2>err.txt || exit /b 2
chosen.exe history 20 2 1 FW3Ast.dll > ResultsGen3D541\history-1.csv 2>err.txt || exit /b 2
chosen.exe original 20 2 0 FW3Ast.dll > ResultsGen3D541\original-0.csv 2>err.txt || exit /b 2
chosen.exe original 20 2 1 FW3Ast.dll > ResultsGen3D541\original-1.csv 2>err.txt || exit /b 2
exit /b 0
