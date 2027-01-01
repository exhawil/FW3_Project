@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D592 || exit /b 1
chosen.exe images 20 2 0 FW3Ast.dll > ResultsGen3D592\images-0.csv 2>err.txt || exit /b 2
chosen.exe images 20 2 1 FW3Ast.dll > ResultsGen3D592\images-1.csv 2>err.txt || exit /b 2
chosen.exe middle 20 2 0 FW3Ast.dll > ResultsGen3D592\middle-0.csv 2>err.txt || exit /b 2
chosen.exe middle 20 2 1 FW3Ast.dll > ResultsGen3D592\middle-1.csv 2>err.txt || exit /b 2
chosen.exe holdout 20 2 0 FW3Ast.dll > ResultsGen3D592\holdout-0.csv 2>err.txt || exit /b 2
chosen.exe holdout 20 2 1 FW3Ast.dll > ResultsGen3D592\holdout-1.csv 2>err.txt || exit /b 2
chosen.exe raster 20 2 0 FW3Ast.dll > ResultsGen3D592\raster-0.csv 2>err.txt || exit /b 2
chosen.exe raster 20 2 1 FW3Ast.dll > ResultsGen3D592\raster-1.csv 2>err.txt || exit /b 2
chosen.exe walk 20 2 0 FW3Ast.dll > ResultsGen3D592\walk-0.csv 2>err.txt || exit /b 2
chosen.exe walk 20 2 1 FW3Ast.dll > ResultsGen3D592\walk-1.csv 2>err.txt || exit /b 2
chosen.exe near 20 2 0 FW3Ast.dll > ResultsGen3D592\near-0.csv 2>err.txt || exit /b 2
chosen.exe near 20 2 1 FW3Ast.dll > ResultsGen3D592\near-1.csv 2>err.txt || exit /b 2
chosen.exe ..\AST948Bench1231\Baseline\02-medium 20 2 0 FW3Ast.dll > ResultsGen3D592\02-medium-0.csv 2>err.txt || exit /b 2
chosen.exe ..\AST948Bench1231\Baseline\02-medium 20 2 1 FW3Ast.dll > ResultsGen3D592\02-medium-1.csv 2>err.txt || exit /b 2
exit /b 0
