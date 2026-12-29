param([string]$Sdk=$env:ANDROID_HOME,[string]$Jdk=$env:JAVA_HOME)
$ErrorActionPreference='Stop'
Push-Location (Join-Path $PSScriptRoot '..')
try {
    $bt="$Sdk\build-tools\35.0.0"
    $clang="$Sdk\ndk\28.2.13676358\toolchains\llvm\prebuilt\windows-x86_64\bin\clang++.exe"
    $data=Join-Path ([Environment]::GetFolderPath('MyDocuments')) 'FW3 Data\FW3 App Player'
    $out="$PWD\build\home"
    $apk=Join-Path (Split-Path $PWD.Path) 'FW3HomeLauncher-Android.apk'
    New-Item -ItemType Directory -Force "$out\lib\x86_64",$data | Out-Null
    $key="$data\home.p12"
    $secret="$data\home.dpapi"
    if(!(Test-Path $key)){
        $env:FW3_KEY=[Convert]::ToBase64String([Security.Cryptography.RandomNumberGenerator]::GetBytes(32))
        ConvertTo-SecureString $env:FW3_KEY -AsPlainText -Force|ConvertFrom-SecureString|Set-Content $secret
        & "$Jdk\bin\keytool.exe" -genkeypair -keystore $key -alias home -keyalg RSA -keysize 3072 -validity 10000 -storepass:env FW3_KEY -dname "CN=FW3 Home Launcher"
        if($LASTEXITCODE){throw 'Signing key creation failed'}
    }else{
        $env:FW3_KEY=[Net.NetworkCredential]::new('',(Get-Content $secret|ConvertTo-SecureString)).Password
    }
    & $clang --target=x86_64-linux-android35 -std=c++20 -Os -fPIC -shared -static-libstdc++ -fno-exceptions -fno-rtti '-Wl,-s' '-Wl,-z,max-page-size=16384' -o "$out/lib/x86_64/libhome.so" home/home.cpp -landroid
    if($LASTEXITCODE){throw 'Compilation failed'}
    & "$bt\aapt2.exe" compile --dir home/res -o "$out\res.zip"
    if($LASTEXITCODE){throw 'Resource compilation failed'}
    & "$bt\aapt2.exe" link --java "$out" -I "$Sdk/platforms/android-35/android.jar" --manifest home/AndroidManifest.xml -o "$out\base.apk" "$out\res.zip"
    if($LASTEXITCODE){throw 'Resource linking failed'}
    $jar="$Sdk/platforms/android-35/android.jar"
    & "$Jdk/bin/javac.exe" -encoding UTF-8 --release 8 -classpath $jar -d $out home/HomeFrame.java home/Preview.java home/Picker.java "$out/com/fw3/home/R.java"
    if($LASTEXITCODE){throw 'Android binding failed'}
    Set-Location $out
    $classes=(Get-ChildItem com/fw3/home/*.class).FullName
    & "$Jdk/bin/java.exe" -cp "$bt/lib/d8.jar" com.android.tools.r8.D8 --lib $jar --min-api 34 --output . $classes
    if($LASTEXITCODE){throw 'DEX failed'}
    & "$bt\aapt.exe" add base.apk lib/x86_64/libhome.so classes.dex
    if($LASTEXITCODE){throw 'Packaging failed'}
    & "$bt\zipalign.exe" -f 4 base.apk aligned.apk
    if($LASTEXITCODE){throw 'Alignment failed'}
    & "$Jdk\bin\java.exe" -jar "$bt/lib/apksigner.jar" sign --ks "$key" --ks-pass env:FW3_KEY --v4-signing-enabled false --out FW3Home.apk aligned.apk
    if($LASTEXITCODE){throw 'Signing failed'}
    Copy-Item FW3Home.apk $apk -Force
    $hash=(Get-FileHash $apk).Hash.ToLowerInvariant()
    Set-Content -Encoding ascii -Path "$PSScriptRoot/home_hash.hpp" -Value ('#define FW3_HOME_HASH L"'+$hash+'"')
} finally {
    Remove-Item Env:FW3_KEY -ErrorAction SilentlyContinue
    Pop-Location
}
