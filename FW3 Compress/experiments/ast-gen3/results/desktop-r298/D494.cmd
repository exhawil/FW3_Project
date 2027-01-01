@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D494 || exit /b 1
verify.exe inf 20 2 0 FW3Ast.dll > ResultsGen3D494\inf-0.csv 2>err.txt || exit /b 2
verify.exe inf 20 2 1 FW3Ast.dll > ResultsGen3D494\inf-1.csv 2>err.txt || exit /b 2
verify.exe mof 20 2 0 FW3Ast.dll > ResultsGen3D494\mof-0.csv 2>err.txt || exit /b 2
verify.exe mof 20 2 1 FW3Ast.dll > ResultsGen3D494\mof-1.csv 2>err.txt || exit /b 2
verify.exe wide 20 2 0 FW3Ast.dll > ResultsGen3D494\wide-0.csv 2>err.txt || exit /b 2
verify.exe wide 20 2 1 FW3Ast.dll > ResultsGen3D494\wide-1.csv 2>err.txt || exit /b 2
verify.exe unseen 20 2 0 FW3Ast.dll > ResultsGen3D494\unseen-0.csv 2>err.txt || exit /b 2
verify.exe unseen 20 2 1 FW3Ast.dll > ResultsGen3D494\unseen-1.csv 2>err.txt || exit /b 2
verify.exe longwords 20 2 0 FW3Ast.dll > ResultsGen3D494\longwords-0.csv 2>err.txt || exit /b 2
verify.exe longwords 20 2 1 FW3Ast.dll > ResultsGen3D494\longwords-1.csv 2>err.txt || exit /b 2
verify.exe ..\AST948Bench1231\Baseline\02-medium 20 2 0 FW3Ast.dll > ResultsGen3D494\02-medium-0.csv 2>err.txt || exit /b 2
verify.exe ..\AST948Bench1231\Baseline\02-medium 20 2 1 FW3Ast.dll > ResultsGen3D494\02-medium-1.csv 2>err.txt || exit /b 2
exit /b 0
