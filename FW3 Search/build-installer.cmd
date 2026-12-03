@echo off
setlocal
where wix >nul 2>&1
if errorlevel 1 (
  echo Install WiX 4 and add wix.exe to PATH.
  exit /b 1
)
call "%~dp0build.cmd"
if errorlevel 1 exit /b 1
pushd "%~dp0"
wix build -arch x64 installer.wxs -o build\FW3Search-Setup.msi
if errorlevel 1 (
  popd
  exit /b 1
)
move /y "build\FW3Search-Setup.msi" "..\FW3Search-Setup.msi"
set "FW3_INSTALLER_RESULT=%ERRORLEVEL%"
popd
exit /b %FW3_INSTALLER_RESULT%
