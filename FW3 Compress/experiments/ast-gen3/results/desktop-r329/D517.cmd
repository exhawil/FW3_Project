@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D517 || exit /b 1
even.exe inf 20 2 0 FW3Ast.dll > ResultsGen3D517\inf-0.csv 2>err.txt || exit /b 2
even.exe inf 20 2 1 FW3Ast.dll > ResultsGen3D517\inf-1.csv 2>err.txt || exit /b 2
even.exe mof 20 2 0 FW3Ast.dll > ResultsGen3D517\mof-0.csv 2>err.txt || exit /b 2
even.exe mof 20 2 1 FW3Ast.dll > ResultsGen3D517\mof-1.csv 2>err.txt || exit /b 2
even.exe wide 20 2 0 FW3Ast.dll > ResultsGen3D517\wide-0.csv 2>err.txt || exit /b 2
even.exe wide 20 2 1 FW3Ast.dll > ResultsGen3D517\wide-1.csv 2>err.txt || exit /b 2
even.exe unseen 20 2 0 FW3Ast.dll > ResultsGen3D517\unseen-0.csv 2>err.txt || exit /b 2
even.exe unseen 20 2 1 FW3Ast.dll > ResultsGen3D517\unseen-1.csv 2>err.txt || exit /b 2
even.exe webster 20 2 0 FW3Ast.dll > ResultsGen3D517\webster-0.csv 2>err.txt || exit /b 2
even.exe webster 20 2 1 FW3Ast.dll > ResultsGen3D517\webster-1.csv 2>err.txt || exit /b 2
even.exe longwords 20 2 0 FW3Ast.dll > ResultsGen3D517\longwords-0.csv 2>err.txt || exit /b 2
even.exe longwords 20 2 1 FW3Ast.dll > ResultsGen3D517\longwords-1.csv 2>err.txt || exit /b 2
even.exe ..\AST948Bench1231\Baseline\02-medium 20 2 0 FW3Ast.dll > ResultsGen3D517\02-medium-0.csv 2>err.txt || exit /b 2
even.exe ..\AST948Bench1231\Baseline\02-medium 20 2 1 FW3Ast.dll > ResultsGen3D517\02-medium-1.csv 2>err.txt || exit /b 2
exit /b 0
