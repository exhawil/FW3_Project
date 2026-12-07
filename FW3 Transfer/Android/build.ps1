param(
    [string]$Sdk = "$env:LOCALAPPDATA/Android/Sdk",
    [string]$Jdk = $env:JAVA_HOME,
    [string]$CMake = "cmake",
    [string]$Ninja = "ninja",
    [string]$Keystore,
    [string]$KeyAlias,
    [string]$BuildDirectory = (Join-Path $PSScriptRoot 'build'),
    [switch]$LocalOnly,
    [switch]$CheckSigning
)
$ErrorActionPreference = 'Stop'

function Run($Tool, [string[]]$Arguments) {
    & $Tool @Arguments
    if ($LASTEXITCODE -ne 0) { throw "$Tool returned $LASTEXITCODE" }
}

function Get-ApkSigner([string]$Apk) {
    $result = & "$tools/apksigner.bat" verify --print-certs $Apk
    if ($LASTEXITCODE -ne 0) { throw "APK verification failed for $Apk" }
    $digests = @(foreach ($line in $result) {
        if ($line -match '^Signer #\d+ certificate SHA-256 digest: ([a-f0-9]{64})$') { $Matches[1] }
    })
    if ($digests.Count -ne 1) { throw "Expected one signing certificate in $Apk" }
    return $digests[0]
}

function Get-KeystoreSigner([string]$Path, [string]$Alias, [string[]]$PasswordArgs) {
    $certificate = & "$Jdk/bin/keytool.exe" -exportcert -rfc -keystore $Path -alias $Alias @PasswordArgs
    if ($LASTEXITCODE -ne 0) { throw '키 저장소에서 지정한 별칭의 공개 인증서를 읽을 수 없습니다.' }
    $encoded = ($certificate -join '') -replace '-----BEGIN CERTIFICATE-----|-----END CERTIFICATE-----|\s',''
    $sha = [Security.Cryptography.SHA256]::Create()
    try { return [BitConverter]::ToString($sha.ComputeHash([Convert]::FromBase64String($encoded))).Replace('-','') }
    finally { $sha.Dispose() }
}

if (!$Jdk) {
    $Jdk = (Get-ChildItem "$env:LOCALAPPDATA/Programs/FW3/Jdk" -Directory | Select-Object -First 1).FullName
}
$env:JAVA_HOME = $Jdk
$platform = Join-Path $Sdk 'platforms/android-35/android.jar'
$tools = Join-Path $Sdk 'build-tools/35.0.0'
$ndk = Join-Path $Sdk 'ndk/28.2.13676358'
$manifest = Join-Path $PSScriptRoot 'AndroidManifest.xml'
$build = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($BuildDirectory)
if ($Keystore) {
    $signing = (Resolve-Path -LiteralPath $Keystore).Path
    if (!$KeyAlias) {
        throw 'Specify -KeyAlias for the supplied keystore.'
    }
} else {
    if ($KeyAlias) { throw '-KeyAlias requires -Keystore.' }
    $signing = Join-Path $build 'debug.jks'
    $signerOptions = @('--ks-key-alias','fw3debug','--ks-pass','pass:android','--key-pass','pass:android')
}
$root = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '../..')).Path
$release = Join-Path $root 'FW3Transfer-Android.apk'
$existingSigner = if ((!$LocalOnly -or $CheckSigning) -and (Test-Path -LiteralPath $release)) { Get-ApkSigner $release }
if ($CheckSigning) {
    if (!$existingSigner) { throw '비교할 기존 FW3Transfer-Android.apk가 없습니다.' }
    if (!$Keystore) { throw '-Keystore와 -KeyAlias로 확인할 키 저장소와 별칭을 지정하세요.' }
    $passwordSource = 'FW3_ANDROID_KEYSTORE_PASSWORD'
    $prompted = $null
    try {
        if (!$env:FW3_ANDROID_KEYSTORE_PASSWORD) {
            $prompted = Read-Host '키 저장소 암호' -AsSecureString
            if (!$prompted.Length) { throw '키 저장소 암호를 입력하세요.' }
            $passwordSource = 'FW3_ANDROID_CHECK_STORE_PASSWORD'
            [Environment]::SetEnvironmentVariable($passwordSource,
                [System.Net.NetworkCredential]::new('', $prompted).Password, 'Process')
        }
        if ((Get-KeystoreSigner $signing $KeyAlias @('-storepass:env',$passwordSource)) -ne $existingSigner) {
            throw '이 키 저장소의 인증서가 기존 FW3Transfer-Android.apk와 다릅니다.'
        }
        Write-Host '기존 FW3Transfer-Android.apk와 같은 서명 인증서입니다.'
    } finally {
        if ($prompted) {
            Remove-Item -LiteralPath 'Env:FW3_ANDROID_CHECK_STORE_PASSWORD' -ErrorAction SilentlyContinue
            $prompted.Dispose()
        }
    }
    return
}
if ($existingSigner -and !$Keystore) {
    if (!(Test-Path -LiteralPath $signing) -or
        (Get-KeystoreSigner $signing 'fw3debug' @('-storepass','android')) -ne $existingSigner) {
        throw '기존 APK에 사용한 -Keystore와 -KeyAlias를 지정하세요. 테스트 빌드는 -LocalOnly를 사용하세요.'
    }
}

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

if (!$Keystore -and !(Test-Path -LiteralPath $signing)) {
    Run "$Jdk/bin/keytool.exe" @('-genkeypair','-keystore',$signing,'-storepass','android','-keypass','android',
        '-alias','fw3debug','-keyalg','RSA','-keysize','2048','-validity','3650','-dname','CN=FW3 Local Debug')
}
$signed = Join-Path $stage 'FW3Transfer-Android.apk'
$promptedPasswords = @{}
try {
    if ($Keystore) {
        $storePasswordSource = 'FW3_ANDROID_KEYSTORE_PASSWORD'
        $keyPasswordSource = 'FW3_ANDROID_KEY_PASSWORD'
        if (!$env:FW3_ANDROID_KEYSTORE_PASSWORD) {
            $storePassword = Read-Host '키 저장소 암호' -AsSecureString
            if (!$storePassword.Length) { throw '키 저장소 암호를 입력하세요.' }
            $storePasswordSource = 'FW3_ANDROID_PROMPTED_STORE_PASSWORD'
            $promptedPasswords[$storePasswordSource] = $storePassword
            if (!$env:FW3_ANDROID_KEY_PASSWORD) {
                $keyPassword = Read-Host '키 암호가 다르면 입력하고, 같으면 Enter' -AsSecureString
                if ($keyPassword.Length) {
                    $keyPasswordSource = 'FW3_ANDROID_PROMPTED_KEY_PASSWORD'
                    $promptedPasswords[$keyPasswordSource] = $keyPassword
                } else { $keyPasswordSource = $storePasswordSource }
            }
        } elseif (!$env:FW3_ANDROID_KEY_PASSWORD) { $keyPasswordSource = $storePasswordSource }
        foreach ($passwordSource in $promptedPasswords.Keys) {
            $password = [System.Net.NetworkCredential]::new('', $promptedPasswords[$passwordSource]).Password
            [Environment]::SetEnvironmentVariable($passwordSource, $password, 'Process')
            $password = $null
        }
        $signerOptions = @('--ks-key-alias',$KeyAlias,'--ks-pass',"env:$storePasswordSource",
            '--key-pass',"env:$keyPasswordSource")
    }
    Run "$tools/apksigner.bat" (@('sign','--v4-signing-enabled','true','--ks',$signing) + $signerOptions +
        @('--out',$signed,$aligned))
} finally {
    foreach ($passwordSource in $promptedPasswords.Keys) {
        Remove-Item -LiteralPath "Env:$passwordSource" -ErrorAction SilentlyContinue
        $promptedPasswords[$passwordSource].Dispose()
    }
}
$certificate = Get-ApkSigner $signed

Add-Type -AssemblyName System.IO.Compression.FileSystem
$apkBytes = (Get-Item -LiteralPath $signed).Length
$archive = [IO.Compression.ZipFile]::OpenRead($signed)
try {
    $contentBytes = ($archive.Entries | Measure-Object -Property Length -Sum).Sum
} finally {
    $archive.Dispose()
}
if ($apkBytes -gt 10000000 -or $contentBytes -gt 10000000) {
    throw "APK size limit exceeded (package $apkBytes bytes, content $contentBytes bytes)."
}
Write-Host "APK package: $apkBytes bytes; unpacked content: $contentBytes bytes"

$final = Join-Path $build 'FW3Transfer-Android.apk'
$signature = "$signed.idsig"
if (!(Test-Path -LiteralPath $signature -PathType Leaf)) {
    throw 'APK v4 signature file was not produced.'
}
if (!$LocalOnly -and (Test-Path -LiteralPath $release) -and (Get-ApkSigner $release) -ne $certificate) {
    throw 'The signing certificate differs from the existing FW3Transfer-Android.apk. Supply its signing keystore.'
}
foreach ($artifact in @(@{Source=$signed; Target=$final}, @{Source=$signature; Target="$final.idsig"})) {
    if (Test-Path -LiteralPath $artifact.Target) {
        [IO.File]::Replace($artifact.Source, $artifact.Target, [NullString]::Value)
    } else {
        [IO.File]::Move($artifact.Source, $artifact.Target)
    }
}
if ($LocalOnly) {
    Get-Item -LiteralPath $final,"$final.idsig" | Select-Object FullName,Length
    return
}
$stagedRelease = Join-Path $root ('.FW3Transfer-Android-' + [guid]::NewGuid().ToString('N') + '.apk')
try {
    Copy-Item -LiteralPath $final -Destination $stagedRelease
    if (Test-Path -LiteralPath $release) {
        [IO.File]::Replace($stagedRelease, $release, [NullString]::Value)
    } else {
        [IO.File]::Move($stagedRelease, $release)
    }
} finally {
    if (Test-Path -LiteralPath $stagedRelease) { Remove-Item -LiteralPath $stagedRelease }
}
Get-Item -LiteralPath $release,$final,"$final.idsig" | Select-Object FullName,Length
