param([string]$Jdk=$env:JAVA_HOME)
$ErrorActionPreference='Stop'
if (!$Jdk) {
    $Jdk = (Get-ChildItem "$env:LOCALAPPDATA/Programs/FW3/Jdk" -Directory | Select-Object -First 1).FullName
}
Push-Location "$PSScriptRoot/.."
try {
    $out=(New-Item -ItemType Directory -Path build/java-folder -Force).FullName
    & "$Jdk/bin/javac.exe" -encoding UTF-8 -d $out Android/java/com/fw3/transfer/viewer/ReceiveStaging.java Android/java/com/fw3/transfer/viewer/FolderCommit.java Android/java/com/fw3/transfer/viewer/ReceiveNames.java Android/java/com/fw3/transfer/viewer/FolderManifest.java Android/java/com/fw3/transfer/viewer/FolderSourceStamp.java tests/ManifestTest.java tests/FolderCommitTest.java tests/FolderWindowTest.java
    if($LASTEXITCODE){throw 'Java compile failed'}
    & "$Jdk/bin/java.exe" -XX:+UseSerialGC -Xms320m -Xmx320m -cp $out com.fw3.transfer.viewer.ManifestTest
    if($LASTEXITCODE){throw 'Android manifest test failed'}
    $vc='C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat'
    cmd.exe /d /c "call ""$vc"" >nul && cl /nologo /EHsc /utf-8 /std:c++20 /O2 /MT /DNOMINMAX /LD /Itests/android-host /I""$Jdk/include"" /I""$Jdk/include/win32"" tests/android-folder.cpp /Fo:build/java-folder/test.obj /Fe:build/java-folder/test.dll"
    if($LASTEXITCODE){throw 'JNI compile failed'}
    & "$Jdk/bin/java.exe" -Xcheck:jni -cp $out com.fw3.transfer.viewer.FolderWindowTest "$out/test.dll"
    if($LASTEXITCODE){throw 'JNI folder test failed'}
} finally {Pop-Location}
