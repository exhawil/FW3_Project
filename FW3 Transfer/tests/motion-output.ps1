param([string]$Worker="$PSScriptRoot/../../FW3 MediaPlay/build/Release/fw3media.exe")
$ErrorActionPreference='Stop'
$Worker=(Resolve-Path -LiteralPath $Worker).Path
Push-Location "$PSScriptRoot/../build"
try {
    $vc='C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat'
    $flags='/nologo /std:c++20 /O2 /Gy /EHsc /MT /utf-8 /DUNICODE /D_UNICODE /DNOMINMAX /DWIN32_LEAN_AND_MEAN'
    cmd.exe /d /c "call ""$vc"" >nul && cl $flags ../tests/motion-output.cpp /Fe:motion-output.exe /link /OPT:REF d3d11.lib dxgi.lib user32.lib"
    if($LASTEXITCODE){throw 'Motion probe build failed'}
    & .\motion-output.exe $Worker
    if($LASTEXITCODE){throw 'Remote worker pixel verification failed'}
} finally {Pop-Location}
