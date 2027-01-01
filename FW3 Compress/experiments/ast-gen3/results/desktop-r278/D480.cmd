@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D480 || exit /b 1
candidate.exe images 20 2 0 FW3Ast.dll > ResultsGen3D480\images-0.csv 2>err.txt || exit /b 2
candidate.exe images 20 2 1 FW3Ast.dll > ResultsGen3D480\images-1.csv 2>err.txt || exit /b 2
candidate.exe holdout 20 2 0 FW3Ast.dll > ResultsGen3D480\holdout-0.csv 2>err.txt || exit /b 2
candidate.exe holdout 20 2 1 FW3Ast.dll > ResultsGen3D480\holdout-1.csv 2>err.txt || exit /b 2
candidate.exe middle 20 2 0 FW3Ast.dll > ResultsGen3D480\middle-0.csv 2>err.txt || exit /b 2
candidate.exe middle 20 2 1 FW3Ast.dll > ResultsGen3D480\middle-1.csv 2>err.txt || exit /b 2
exit /b 0
