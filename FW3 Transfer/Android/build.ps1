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

function Assert-JniCallbacks($ClassPath) {
    $package = 'com.fw3.transfer.viewer'
    $descriptor = '"(?<name>[A-Za-z][A-Za-z0-9]*)"\s*,\s*"(?<signature>\([^\r\n"]*\)[^\r\n"]+)"'
    $patterns = @{
        Transport = @(
            @{ File = 'transport_link.hpp'; Pattern = '\b(?<lookup>method|static_method)\(\s*' + $descriptor }
            @{ File = '*.cpp'; Pattern = '\.value\(\s*' + $descriptor }
            @{ File = 'viewer.cpp'; Pattern = '\bGetMethodID\(transportType,\s*' + $descriptor }
        )
        FileTransfer = @(
            @{ File = 'file_transfer.cpp'; Pattern = '\bmethod\(\s*' + $descriptor }
            @{ File = 'file_transfer.cpp'; Pattern = '\bcall\(\s*"(?<name>[A-Za-z][A-Za-z0-9]*)"'; Signature = '()V' }
        )
        ViewerActivity = @(
            @{ File = 'viewer.cpp'; Pattern = '\bGetMethodID\((?:type|env->GetObjectClass\(activity\)),\s*' + $descriptor }
        )
    }
    $count = 0
    foreach ($class in $patterns.Keys) {
        $listing = & "$Jdk/bin/javap.exe" -classpath $ClassPath -p -s "$package.$class"
        if ($LASTEXITCODE -ne 0) { throw "Could not inspect compiled JNI class $class" }
        $methods = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
        $declarations = '(?m)^\s*(?<declaration>[^;\r\n]*?)\b(?<name>[\w$]+)\([^\r\n)]*\)[^;\r\n]*;[^\S\r\n]*\r?\n\s*descriptor:\s*(?<signature>\S+)'
        foreach ($entry in [regex]::Matches(($listing -join "`n"), $declarations)) {
            $kind = if ($entry.Groups['declaration'].Value -cmatch '\bstatic\b') { 'static' } else { 'instance' }
            [void]$methods.Add("$kind $($entry.Groups['name'].Value)$($entry.Groups['signature'].Value)")
        }
        $callbacks = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
        foreach ($source in $patterns[$class]) {
            $code = Get-Content -Path (Join-Path $PSScriptRoot $source.File) -Raw
            foreach ($entry in [regex]::Matches(($code -join "`n"), $source.Pattern)) {
                $kind = if ($entry.Groups['lookup'].Value -ceq 'static_method') { 'static' } else { 'instance' }
                $signature = if ($source.Signature) { $source.Signature } else { $entry.Groups['signature'].Value }
                [void]$callbacks.Add("$kind $($entry.Groups['name'].Value)$signature")
            }
        }
        if (!$callbacks.Count) { throw "No native callbacks found for $class" }
        foreach ($callback in $callbacks) {
            if (!$methods.Contains($callback)) { throw "Missing compiled JNI callback $class $callback" }
        }
        $count += $callbacks.Count
    }
    Write-Host "Verified $count JNI callbacks against compiled Java classes"
}

function Assert-JniExports($Headers, $Library) {
    $expected = @(Get-ChildItem -LiteralPath $Headers -File -Filter '*.h' |
        Select-String -Pattern '\bJNICALL\s+(Java_\w+)' |
        ForEach-Object { $_.Matches[0].Groups[1].Value })
    if (!$expected.Count) { throw 'No Java native declarations were generated' }
    $symbols = & "$ndk/toolchains/llvm/prebuilt/windows-x86_64/bin/llvm-nm.exe" --dynamic --defined-only --format=posix $Library
    if ($LASTEXITCODE -ne 0) { throw "Could not inspect JNI exports in $Library" }
    $actual = @($symbols | ForEach-Object {
        if ($_ -cmatch '^(Java_\w+)\s') { $Matches[1] }
    })
    $difference = @(Compare-Object -ReferenceObject $expected -DifferenceObject $actual -CaseSensitive)
    if ($difference.Count) {
        $details = $difference | ForEach-Object {
            if ($_.SideIndicator -eq '<=') { "Missing native export $($_.InputObject)" }
            else { "Native export has no Java declaration $($_.InputObject)" }
        }
        throw ($details -join [Environment]::NewLine)
    }
    Write-Host "Verified $($expected.Count) Java native declarations against packaged JNI exports"
}

function Move-ApkArtifact([string]$Source, [string]$Target) {
    for ($attempt = 0; ; $attempt++) {
        try {
            [IO.File]::Move($Source, $Target, $true)
            return
        } catch {
            $code = $_.Exception.GetBaseException().HResult -band 0xffff
            if ($attempt -ge 4 -or $code -notin @(5, 32, 33)) { throw }
            Start-Sleep -Milliseconds 150
        }
    }
}

function Publish-ApkPair([string]$Source, [string]$Target, [string]$ReleaseCertificate) {
    $path = [IO.Path]::GetFullPath($Target).ToUpperInvariant()
    $key = [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData([Text.Encoding]::UTF8.GetBytes($path)))
    $mutex = [Threading.Mutex]::new($false, "Local\FW3TransferApk-$key")
    $locked = $false
    $keepBackups = $false
    $id = [guid]::NewGuid().ToString('N')
    $artifacts = @('', '.idsig') | ForEach-Object {
        @{ Source = "$Source$_"; Target = "$Target$_"; Stage = "$Target$_.$id.tmp"; Backup = "$Target$_.$id.bak";
           Published = $false }
    }
    try {
        try { $locked = $mutex.WaitOne(10000) }
        catch [Threading.AbandonedMutexException] { $locked = $true }
        if (!$locked) { throw "Another build is publishing $Target" }
        if ($ReleaseCertificate -and [IO.File]::Exists($Target) -and (Get-ApkSigner $Target) -ne $ReleaseCertificate) {
            throw 'The signing certificate differs from the existing FW3Transfer-Android.apk. Supply its signing keystore.'
        }
        foreach ($artifact in $artifacts) {
            [IO.File]::Copy($artifact.Source, $artifact.Stage)
            if ([IO.File]::Exists($artifact.Target)) { [IO.File]::Copy($artifact.Target, $artifact.Backup) }
        }
        try {
            foreach ($artifact in $artifacts) {
                Move-ApkArtifact $artifact.Stage $artifact.Target
                $artifact.Published = $true
            }
        } catch {
            $publishError = $_
            $rollbackErrors = foreach ($artifact in $artifacts) {
                if (!$artifact.Published) { continue }
                try {
                    if ([IO.File]::Exists($artifact.Backup)) { Move-ApkArtifact $artifact.Backup $artifact.Target }
                    else { [IO.File]::Delete($artifact.Target) }
                } catch { $_.Exception.Message }
            }
            if ($rollbackErrors) {
                $keepBackups = $true
                throw "APK publication failed: $publishError. Rollback failed: $rollbackErrors. Backups end in .$id.bak."
            }
            throw
        }
    } finally {
        if ($locked) {
            foreach ($artifact in $artifacts) {
                Remove-Item -LiteralPath $artifact.Stage -ErrorAction SilentlyContinue
                if (!$keepBackups) { Remove-Item -LiteralPath $artifact.Backup -ErrorAction SilentlyContinue }
            }
            $mutex.ReleaseMutex()
        }
        $mutex.Dispose()
    }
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
$sshVersion = '2.28.9'
$sshHash = 'C474D2EAEBC8B7D9FF019D9BEC37EDE5D8D9A102CEAE5FCEC39B79CEE0402C98'
$sshDir = Join-Path $build 'ssh-dependency'
New-Item -Force -ItemType Directory $sshDir | Out-Null
$sshJar = Join-Path $sshDir "jsch-$sshVersion.jar"
if (!(Test-Path -LiteralPath $sshJar)) {
    Invoke-WebRequest "https://repo.maven.apache.org/maven2/com/github/mwiede/jsch/$sshVersion/jsch-$sshVersion.jar" -OutFile "$sshJar.download"
    if ((Get-FileHash -LiteralPath "$sshJar.download" -Algorithm SHA256).Hash -ne $sshHash) {
        throw 'JSch package checksum does not match'
    }
    Move-Item -LiteralPath "$sshJar.download" -Destination $sshJar
}
if ((Get-FileHash -LiteralPath $sshJar -Algorithm SHA256).Hash -ne $sshHash) {
    throw 'JSch package checksum does not match'
}
Run $CMake @('-S',$PSScriptRoot,'-B',$native,'-G','Ninja',"-DCMAKE_MAKE_PROGRAM=$Ninja",
    "-DCMAKE_TOOLCHAIN_FILE=$ndk/build/cmake/android.toolchain.cmake",'-DANDROID_ABI=arm64-v8a',
    '-DANDROID_PLATFORM=android-30','-DANDROID_STL=c++_static','-DCMAKE_BUILD_TYPE=Release')
Run $CMake @('--build',$native)

$stageName = 'package-' + [guid]::NewGuid().ToString('N')
$stage = (New-Item -ItemType Directory -Path (Join-Path $build $stageName)).FullName
try {
    $classes = Join-Path $stage 'classes'
    $libs = Join-Path $stage 'lib/arm64-v8a'
    $generated = Join-Path $stage 'generated'
    $headers = Join-Path $stage 'jni-headers'
    New-Item -Force -ItemType Directory $classes,$libs,$generated,$headers | Out-Null

    Copy-Item (Join-Path $native 'libfw3viewer.so') $libs

    $apk = Join-Path $stage 'unaligned.apk'
    $resources = Join-Path $stage 'resources.zip'
    Run "$tools/aapt2.exe" @('compile','--dir',(Join-Path $PSScriptRoot 'res'),'-o',$resources)
    Run "$tools/aapt2.exe" @('link','-I',$platform,'--manifest',$manifest,'--java',$generated,'-o',$apk,$resources)
    $sources = @(Get-ChildItem (Join-Path $PSScriptRoot 'java'),$generated -Recurse -File -Filter '*.java' |
        ForEach-Object FullName)
    Run "$Jdk/bin/javac.exe" (@('-encoding','UTF-8','-source','17','-target','17','-classpath',"$platform;$sshJar",
        '-d',$classes,'-h',$headers) + $sources)
    Assert-JniCallbacks $classes
    Assert-JniExports $headers (Join-Path $libs 'libfw3viewer.so')
    $classJar = Join-Path $stage 'viewer.jar'
    Run "$Jdk/bin/jar.exe" @('cf',$classJar,'-C',$classes,'.')
    Run "$tools/d8.bat" @('--lib',$platform,'--min-api','30','--output',$stage,$classJar,$sshJar)
    $licenses = New-Item -ItemType Directory (Join-Path $stage 'assets/licenses/jsch')
    $archive = [IO.Compression.ZipFile]::OpenRead($sshJar)
    try {
        foreach ($entry in $archive.Entries) {
            if ($entry.FullName -like 'META-INF/LICENSE*.txt') {
                [IO.Compression.ZipFileExtensions]::ExtractToFile($entry, (Join-Path $licenses.FullName $entry.Name))
            }
        }
    } finally { $archive.Dispose() }
    Run "$Jdk/bin/jar.exe" @('uf',$apk,'-C',$stage,'classes.dex','-C',$stage,'lib','-C',$stage,'assets')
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
    Publish-ApkPair $signed $final
    if ($LocalOnly) {
        Get-Item -LiteralPath $final,"$final.idsig" | Select-Object FullName,Length
        return
    }
    Publish-ApkPair $signed $release $certificate
    Get-Item -LiteralPath $release,"$release.idsig",$final,"$final.idsig" | Select-Object FullName,Length
} finally {
    $item = Get-Item -LiteralPath $stage -ErrorAction SilentlyContinue
    $parent = Resolve-Path -LiteralPath $build -ErrorAction SilentlyContinue
    if ($item -is [IO.DirectoryInfo] -and $item.Parent.FullName -eq $parent.ProviderPath -and
        $item.Name -ceq $stageName -and !($item.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
        try { Remove-Item -LiteralPath $item.FullName -Recurse -Force }
        catch { Write-Warning "Could not remove the temporary APK build folder $stage" }
    }
}
