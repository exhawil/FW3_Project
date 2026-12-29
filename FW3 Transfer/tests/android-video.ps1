param([string]$Jdk=$env:JAVA_HOME)
$ErrorActionPreference='Stop'
if (!$Jdk) {
    $Jdk = (Get-ChildItem "$env:LOCALAPPDATA/Programs/FW3/Jdk" -Directory | Select-Object -First 1).FullName
}
Push-Location "$PSScriptRoot/.."
try {
    & "$Jdk/bin/javac.exe" -encoding UTF-8 -d build/java-video Android/java/com/fw3/transfer/viewer/VideoDatagrams.java Android/java/com/fw3/transfer/viewer/EncoderEvents.java tests/VideoSocketTest.java
    if($LASTEXITCODE){throw 'Java compile failed'}
    $out=(Resolve-Path build/java-video).Path
    $vc='C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat'
    cmd.exe /d /c "call ""$vc"" >nul && cl /nologo /EHsc /utf-8 /std:c++20 /O2 /MT /DNOMINMAX tests/android-audio.cpp /Fo:build/java-video/audio.obj /Fe:build/java-video/audio.exe && build\java-video\audio.exe"
    if($LASTEXITCODE){throw 'Audio playback test failed'}
    cmd.exe /d /c "call ""$vc"" >nul && cl /nologo /EHsc /utf-8 /std:c++20 /O2 /MT /DNOMINMAX tests/codec-events.cpp /Fo:build/java-video/events.obj /Fe:build/java-video/events.exe && build\java-video\events.exe"
    if($LASTEXITCODE){throw 'Codec event test failed'}
    cmd.exe /d /c "call ""$vc"" >nul && cl /nologo /EHsc /utf-8 /std:c++20 /O2 /MT /DNOMINMAX /LD /I""$Jdk/include"" /I""$Jdk/include/win32"" tests/android-video.cpp /Fo:build/java-video/test.obj /Fe:build/java-video/test.dll"
    if($LASTEXITCODE){throw 'JNI compile failed'}
    & "$Jdk/bin/java.exe" -Xcheck:jni -cp build/java-video com.fw3.transfer.viewer.VideoSocketTest "$out/test.dll"
    if($LASTEXITCODE){throw 'Java video test failed'}
} finally { Pop-Location }
