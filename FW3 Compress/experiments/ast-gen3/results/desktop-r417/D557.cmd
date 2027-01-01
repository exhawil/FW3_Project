@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D557 || exit /b 1
three.exe ..\AST948Bench1231\Baseline\02-medium 20 2 1 FW3Ast.dll > ResultsGen3D557\02-medium-1.csv 2>err.txt || exit /b 2
three.exe ..\AST948Bench1231\Baseline\02-medium 20 2 2 FW3Ast.dll > ResultsGen3D557\02-medium-2.csv 2>err.txt || exit /b 2
three.exe history 20 2 1 FW3Ast.dll > ResultsGen3D557\history-1.csv 2>err.txt || exit /b 2
three.exe history 20 2 2 FW3Ast.dll > ResultsGen3D557\history-2.csv 2>err.txt || exit /b 2
three.exe original 20 2 1 FW3Ast.dll > ResultsGen3D557\original-1.csv 2>err.txt || exit /b 2
three.exe original 20 2 2 FW3Ast.dll > ResultsGen3D557\original-2.csv 2>err.txt || exit /b 2
three.exe libraries 20 2 1 FW3Ast.dll > ResultsGen3D557\libraries-1.csv 2>err.txt || exit /b 2
three.exe libraries 20 2 2 FW3Ast.dll > ResultsGen3D557\libraries-2.csv 2>err.txt || exit /b 2
three.exe split 20 2 1 FW3Ast.dll > ResultsGen3D557\split-1.csv 2>err.txt || exit /b 2
three.exe split 20 2 2 FW3Ast.dll > ResultsGen3D557\split-2.csv 2>err.txt || exit /b 2
exit /b 0
