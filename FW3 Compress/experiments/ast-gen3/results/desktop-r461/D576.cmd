@echo off
setlocal
cd /d "%~dp0"
mkdir ResultsGen3D576 || exit /b 1
compact.exe original 20 2 0 FW3Ast.dll > ResultsGen3D576\original-0.csv 2>err.txt || exit /b 2
compact.exe original 20 2 1 FW3Ast.dll > ResultsGen3D576\original-1.csv 2>err.txt || exit /b 2
compact.exe programs 20 2 0 FW3Ast.dll > ResultsGen3D576\programs-0.csv 2>err.txt || exit /b 2
compact.exe programs 20 2 1 FW3Ast.dll > ResultsGen3D576\programs-1.csv 2>err.txt || exit /b 2
compact.exe fonts 20 2 0 FW3Ast.dll > ResultsGen3D576\fonts-0.csv 2>err.txt || exit /b 2
compact.exe fonts 20 2 1 FW3Ast.dll > ResultsGen3D576\fonts-1.csv 2>err.txt || exit /b 2
compact.exe holdout 20 2 0 FW3Ast.dll > ResultsGen3D576\holdout-0.csv 2>err.txt || exit /b 2
compact.exe holdout 20 2 1 FW3Ast.dll > ResultsGen3D576\holdout-1.csv 2>err.txt || exit /b 2
compact.exe images 20 2 0 FW3Ast.dll > ResultsGen3D576\images-0.csv 2>err.txt || exit /b 2
compact.exe images 20 2 1 FW3Ast.dll > ResultsGen3D576\images-1.csv 2>err.txt || exit /b 2
compact.exe raster 20 2 0 FW3Ast.dll > ResultsGen3D576\raster-0.csv 2>err.txt || exit /b 2
compact.exe raster 20 2 1 FW3Ast.dll > ResultsGen3D576\raster-1.csv 2>err.txt || exit /b 2
exit /b 0
