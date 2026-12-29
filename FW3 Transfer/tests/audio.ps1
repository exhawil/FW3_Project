param([switch]$Device)
$ErrorActionPreference='Stop'
Push-Location "$PSScriptRoot/../build"
try {
    $vc='C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat'
    $flags='/nologo /I.. /EHsc /utf-8 /std:c++20 /O2 /MT /Gy /DNOMINMAX /DWIN32_LEAN_AND_MEAN /D_WIN32_WINNT=0x0A00'
    $libs=((Select-String -SimpleMatch '<AdditionalDependencies>Release\transfer.lib' fw3lan.vcxproj |Select-Object -First 1).Line.Trim() -replace '<[^>]*>','').Replace(';',' ')
    if(!$libs){throw 'Build Release first'}
    # Compile the actual WASAPI playback loop with a test-only sample counter.
    # Force AUDCLNT_BUFFERFLAGS_SILENT. Never change endpoint volume or capture audio.
    $code=Get-Content -Raw -Encoding utf8 ../remote_audio.cpp
    $release='check(writer->ReleaseBuffer(frames, read ? 0 : AUDCLNT_BUFFERFLAGS_SILENT));'
    if(!$code.Contains($release)){throw 'Playback test hook not found'}
    $code.Replace($release,'::observe(bytes.first(read)); check(writer->ReleaseBuffer(frames, AUDCLNT_BUFFERFLAGS_SILENT));') |
        Set-Content -Encoding utf8 audio-test-source.cpp
    cmd.exe /d /c "call ""$vc"" >nul && cl $flags /I. ../tests/audio.cpp /Fe:audio-test.exe /link /OPT:REF $libs"
    if($LASTEXITCODE){throw 'Build failed'}
    if($Device){& .\audio-test.exe --device}else{& .\audio-test.exe}
    if($LASTEXITCODE){throw 'Audio test failed'}
} finally {Pop-Location}
