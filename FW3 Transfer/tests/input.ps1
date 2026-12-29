$ErrorActionPreference='Stop'
Push-Location "$PSScriptRoot/../build"
try {
    $vc='C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat'
    $flags='/nologo /I.. /EHsc /utf-8 /std:c++20 /O2 /MT /DNOMINMAX /DWIN32_LEAN_AND_MEAN /D_WIN32_WINNT=0x0A00'
    cmd.exe /d /c "call ""$vc"" >nul && cl $flags ../tests/input.cpp ../remote_gamepad_win.cpp ../remote_tls.cpp /Fe:input-test.exe /link bcrypt.lib crypt32.lib ncrypt.lib secur32.lib ws2_32.lib ole32.lib user32.lib"
    if($LASTEXITCODE){throw 'Build failed'}
    & .\input-test.exe
    if($LASTEXITCODE){throw 'Input tests failed'}
} finally {Pop-Location}
