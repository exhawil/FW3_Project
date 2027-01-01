@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D609 || exit /b 1
fresh.exe managed 20 2 0 FW3Ast.dll > ResultsGen3D609\managed-0.csv 2>err.txt || exit /b 2
fresh.exe managed 20 2 1 FW3Ast.dll > ResultsGen3D609\managed-1.csv 2>err.txt || exit /b 2
fresh.exe libraries 20 2 0 FW3Ast.dll > ResultsGen3D609\libraries-0.csv 2>err.txt || exit /b 2
fresh.exe libraries 20 2 1 FW3Ast.dll > ResultsGen3D609\libraries-1.csv 2>err.txt || exit /b 2
fresh.exe components 20 2 0 FW3Ast.dll > ResultsGen3D609\components-0.csv 2>err.txt || exit /b 2
fresh.exe components 20 2 1 FW3Ast.dll > ResultsGen3D609\components-1.csv 2>err.txt || exit /b 2
fresh.exe ..\AST948Bench1231\Baseline\02-medium 20 2 0 FW3Ast.dll > ResultsGen3D609\02-medium-0.csv 2>err.txt || exit /b 2
fresh.exe ..\AST948Bench1231\Baseline\02-medium 20 2 1 FW3Ast.dll > ResultsGen3D609\02-medium-1.csv 2>err.txt || exit /b 2
fresh.exe original 20 2 0 FW3Ast.dll > ResultsGen3D609\original-0.csv 2>err.txt || exit /b 2
fresh.exe original 20 2 1 FW3Ast.dll > ResultsGen3D609\original-1.csv 2>err.txt || exit /b 2
fresh.exe jumbo 20 2 0 FW3Ast.dll > ResultsGen3D609\jumbo-0.csv 2>err.txt || exit /b 2
fresh.exe jumbo 20 2 1 FW3Ast.dll > ResultsGen3D609\jumbo-1.csv 2>err.txt || exit /b 2
fresh.exe repository 20 2 0 FW3Ast.dll > ResultsGen3D609\repository-0.csv 2>err.txt || exit /b 2
fresh.exe repository 20 2 1 FW3Ast.dll > ResultsGen3D609\repository-1.csv 2>err.txt || exit /b 2
exit /b 0
