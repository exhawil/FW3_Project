@echo off
setlocal
cd /d "%~dp0"
call "%ProgramFiles(x86)%\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
nvcc -O3 -std=c++17 -arch=sm_120 --shared -Xcompiler /MT,/utf-8 expand.cu -o scan.dll >compile.log 2>&1
if errorlevel 1 (type compile.log & exit /b 2)
echo READY
