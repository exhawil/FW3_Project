@echo off
setlocal
for /f "usebackq delims=" %%I in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "MFT_VS=%%I"
if not defined MFT_VS (
  echo Install Visual Studio C++ Build Tools and the Windows SDK.
  exit /b 1
)
call "%MFT_VS%\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 exit /b 1
pushd "%~dp0"
if not exist build mkdir build
rc /nologo /fo build\FW3Search.res FW3Search.rc
if errorlevel 1 (
  popd
  exit /b 1
)
cl /nologo /std:c++20 /O2 /MT /EHsc /W4 /utf-8 /DUNICODE /D_UNICODE /I"..\FW3 UI_Core" /Fo"build\\" /Fe"build\FW3Search.exe" main.cpp index.cpp toolbar.cpp file_icons.cpp panels.cpp open_files.cpp open_file_snapshot.cpp preview.cpp "..\FW3 UI_Core\Fw3Ui.cpp" "..\FW3 UI_Core\Fw3Tabs.cpp" "..\FW3 UI_Core\Fw3Save.cpp" "..\FW3 UI_Core\Fw3Capture.cpp" "..\FW3 UI_Core\Fw3Preview.cpp" build\FW3Search.res /link /SUBSYSTEM:WINDOWS /MANIFEST:EMBED "/MANIFESTINPUT:..\FW3 UI_Core\controls.manifest" /MANIFESTUAC:level='requireAdministrator' ole32.lib shell32.lib advapi32.lib
set "MFT_BUILD_RESULT=%ERRORLEVEL%"
if "%MFT_BUILD_RESULT%"=="0" (
  cl /nologo /std:c++20 /O2 /MT /EHsc /W4 /utf-8 /Gy /Gw /DUNICODE /D_UNICODE /Fo"build\\" /Fe"build\fw3search-cli.exe" search_cli.cpp build\index.obj /link /SUBSYSTEM:CONSOLE /OPT:REF /OPT:ICF /MANIFESTUAC:level='asInvoker' advapi32.lib
  if errorlevel 1 set "MFT_BUILD_RESULT=1"
)
popd
exit /b %MFT_BUILD_RESULT%
