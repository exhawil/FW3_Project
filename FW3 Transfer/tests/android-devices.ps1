param([string]$Jdk=$env:JAVA_HOME)
$ErrorActionPreference='Stop'
if (!$Jdk) {
    $Jdk = (Get-ChildItem "$env:LOCALAPPDATA/Programs/FW3/Jdk" -Directory | Select-Object -First 1).FullName
}
Push-Location "$PSScriptRoot/.."
try {
    & "$Jdk/bin/javac.exe" -encoding UTF-8 -d build/java-devices Android/java/com/fw3/transfer/viewer/DeviceRows.java tests/DeviceRowsTest.java
    if($LASTEXITCODE){throw 'Java compile failed'}
    & "$Jdk/bin/java.exe" -cp build/java-devices com.fw3.transfer.viewer.DeviceRowsTest
    if($LASTEXITCODE){throw 'Device list test failed'}
} finally { Pop-Location }
