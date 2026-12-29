$ErrorActionPreference='Stop'
Push-Location "$PSScriptRoot/../build"
try {
    $vc='C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat'
    $flags='/nologo /I.. /EHsc /utf-8 /std:c++20 /O2 /DNOMINMAX /DWIN32_LEAN_AND_MEAN /D_WIN32_WINNT=0x0A00'
    $libs='bcrypt.lib crypt32.lib ncrypt.lib secur32.lib ws2_32.lib ole32.lib'
    cmd.exe /d /c "call ""$vc"" >nul && cl $flags ../tests/playout.cpp /Fe:playout.exe && playout.exe"
    if($LASTEXITCODE){throw 'Playout timing test failed'}
    cmd.exe /d /c "call ""$vc"" >nul && cl $flags ../tests/idle.cpp /Fe:idle-test.exe && idle-test.exe"
    if($LASTEXITCODE){throw 'Deadline test failed'}
    cmd.exe /d /c "call ""$vc"" >nul && cl $flags ../tests/transport.cpp ../remote_video_lane_win.cpp ../remote_tls.cpp /Fe:video-test.exe /link $libs"
    if($LASTEXITCODE){throw 'Build failed'}
    & .\video-test.exe
    if($LASTEXITCODE){throw 'Video or TLS test failed'}
} finally {Pop-Location}
