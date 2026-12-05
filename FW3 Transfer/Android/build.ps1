param(
    [string]$Sdk = "$env:LOCALAPPDATA/Android/Sdk",
    [string]$Jdk = $env:JAVA_HOME,
    [string]$CMake = "cmake",
    [string]$Ninja = "ninja"
)
$ErrorActionPreference = 'Stop'

function Run($Tool, [string[]]$Arguments) {
    & $Tool @Arguments
    if ($LASTEXITCODE -ne 0) { throw "$Tool returned $LASTEXITCODE" }
}

if (!$Jdk) {
    $Jdk = (Get-ChildItem "$env:LOCALAPPDATA/Programs/FW3/Jdk" -Directory | Select-Object -First 1).FullName
}
$env:JAVA_HOME = $Jdk
$platform = Join-Path $Sdk 'platforms/android-35/android.jar'
$tools = Join-Path $Sdk 'build-tools/35.0.0'
$ndk = Join-Path $Sdk 'ndk/28.2.13676358'
$manifest = Join-Path $PSScriptRoot 'AndroidManifest.xml'
$build = Join-Path $PSScriptRoot 'build'
$native = Join-Path $build 'native'
$stage = Join-Path $build ('package-' + [guid]::NewGuid().ToString('N'))
$classes = Join-Path $stage 'classes'
$libs = Join-Path $stage 'lib/arm64-v8a'
$generated = Join-Path $stage 'generated'
New-Item -Force -ItemType Directory $classes,$libs,$generated | Out-Null

Run $CMake @('-S',$PSScriptRoot,'-B',$native,'-G','Ninja',"-DCMAKE_MAKE_PROGRAM=$Ninja",
    "-DCMAKE_TOOLCHAIN_FILE=$ndk/build/cmake/android.toolchain.cmake",'-DANDROID_ABI=arm64-v8a',
    '-DANDROID_PLATFORM=android-30','-DANDROID_STL=c++_static','-DCMAKE_BUILD_TYPE=Release')
Run $CMake @('--build',$native)
Copy-Item (Join-Path $native 'libfw3viewer.so') $libs

$apk = Join-Path $stage 'unaligned.apk'
$resources = Join-Path $stage 'resources.zip'
Run "$tools/aapt2.exe" @('compile','--dir',(Join-Path $PSScriptRoot 'res'),'-o',$resources)
Run "$tools/aapt2.exe" @('link','-I',$platform,'--manifest',$manifest,'--java',$generated,'-o',$apk,$resources)
$sources = @(Get-ChildItem (Join-Path $PSScriptRoot 'java'),$generated -Recurse -File -Filter '*.java' |
    ForEach-Object FullName)
Run "$Jdk/bin/javac.exe" (@('-encoding','UTF-8','-source','17','-target','17','-classpath',$platform,'-d',$classes) + $sources)
$classJar = Join-Path $stage 'viewer.jar'
Run "$Jdk/bin/jar.exe" @('cf',$classJar,'-C',$classes,'.')
Run "$tools/d8.bat" @('--lib',$platform,'--min-api','30','--output',$stage,$classJar)
Run "$Jdk/bin/jar.exe" @('uf',$apk,'-C',$stage,'classes.dex','-C',$stage,'lib')
$aligned = Join-Path $stage 'aligned.apk'
Run "$tools/zipalign.exe" @('-f','4',$apk,$aligned)

$signing = Join-Path $build 'debug.jks'
if (!(Test-Path -LiteralPath $signing)) {
    Run "$Jdk/bin/keytool.exe" @('-genkeypair','-keystore',$signing,'-storepass','android','-keypass','android',
        '-alias','fw3debug','-keyalg','RSA','-keysize','2048','-validity','3650','-dname','CN=FW3 Local Debug')
}
$final = Join-Path $build 'FW3Transfer-Android.apk'
Run "$tools/apksigner.bat" @('sign','--ks',$signing,'--ks-pass','pass:android','--key-pass','pass:android',
    '--out',$final,$aligned)
Run "$tools/apksigner.bat" @('verify','--verbose',$final)
$root = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '../..')).Path
$release = Join-Path $root 'FW3Transfer-Android.apk'
$stagedRelease = Join-Path $stage 'FW3Transfer-Android.apk'
Copy-Item -LiteralPath $final -Destination $stagedRelease
if (Test-Path -LiteralPath $release) {
    [IO.File]::Replace($stagedRelease, $release, [NullString]::Value)
} else {
    [IO.File]::Move($stagedRelease, $release)
}
Get-Item -LiteralPath $release | Select-Object FullName,Length
