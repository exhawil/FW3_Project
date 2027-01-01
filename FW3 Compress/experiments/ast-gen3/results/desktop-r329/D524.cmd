@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D524 || exit /b 1
selected.exe inf 20 2 0 FW3Ast.dll > ResultsGen3D524\inf-0.csv 2>err.txt || exit /b 2
selected.exe inf 20 2 1 FW3Ast.dll > ResultsGen3D524\inf-1.csv 2>err.txt || exit /b 2
selected.exe mof 20 2 0 FW3Ast.dll > ResultsGen3D524\mof-0.csv 2>err.txt || exit /b 2
selected.exe mof 20 2 1 FW3Ast.dll > ResultsGen3D524\mof-1.csv 2>err.txt || exit /b 2
selected.exe wide 20 2 0 FW3Ast.dll > ResultsGen3D524\wide-0.csv 2>err.txt || exit /b 2
selected.exe wide 20 2 1 FW3Ast.dll > ResultsGen3D524\wide-1.csv 2>err.txt || exit /b 2
selected.exe unseen 20 2 0 FW3Ast.dll > ResultsGen3D524\unseen-0.csv 2>err.txt || exit /b 2
selected.exe unseen 20 2 1 FW3Ast.dll > ResultsGen3D524\unseen-1.csv 2>err.txt || exit /b 2
selected.exe webster 20 2 0 FW3Ast.dll > ResultsGen3D524\webster-0.csv 2>err.txt || exit /b 2
selected.exe webster 20 2 1 FW3Ast.dll > ResultsGen3D524\webster-1.csv 2>err.txt || exit /b 2
selected.exe longwords 20 2 0 FW3Ast.dll > ResultsGen3D524\longwords-0.csv 2>err.txt || exit /b 2
selected.exe longwords 20 2 1 FW3Ast.dll > ResultsGen3D524\longwords-1.csv 2>err.txt || exit /b 2
selected.exe ..\AST948Bench1231\Baseline\02-medium 20 2 0 FW3Ast.dll > ResultsGen3D524\02-medium-0.csv 2>err.txt || exit /b 2
selected.exe ..\AST948Bench1231\Baseline\02-medium 20 2 1 FW3Ast.dll > ResultsGen3D524\02-medium-1.csv 2>err.txt || exit /b 2
exit /b 0
