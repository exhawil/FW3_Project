# Stage the locally built AOSP image. minigbm keeps the Android 15 Lab data.
param([string]$Build='D:\FW3 Data\FW3 App Player\AOSP',[switch]$Activate,[switch]$Slim,[switch]$Minigbm)
$ErrorActionPreference='Stop'
$root=Join-Path ([Environment]::GetFolderPath('MyDocuments')) 'FW3 Data\FW3 App Player'
$name=if($Minigbm){'FW3-AOSP-15-slim-minigbm'}elseif($Slim){'FW3-AOSP-15-slim'}else{'FW3-AOSP-15'}
$zip=Join-Path $Build "$name.zip"
$hash=(Get-FileHash -LiteralPath $zip -Algorithm SHA256).Hash
if((Get-Content -LiteralPath "$Build\$name.sha256" -Raw).Split(' ')[0] -ne $hash){throw 'Image digest mismatch'}
$relative="system-images/android-35/fw3-$($hash.Substring(0,12))"
$dest=Join-Path "$root\sdk" $relative
if(!(Test-Path -LiteralPath $dest)){
    $temp="$dest-$([guid]::NewGuid())"
    [IO.Compression.ZipFile]::ExtractToDirectory($zip,$temp)
    foreach($name in 'system.img','ramdisk.img','vendor.img','kernel-ranchu','source.properties'){
        if(!(Get-Item -LiteralPath "$temp\x86_64\$name").Length){throw "Empty $name"}
    }
    [IO.Directory]::Move($temp,$dest)
}
Write-Output $dest
if($Minigbm -and !(Select-String -LiteralPath "$dest\x86_64\advancedFeatures.ini" -Pattern '^\s*Minigbm\s*=\s*on\s*$' -Quiet)){
    throw 'minigbm image does not enable the allocator'
}
if(!$Activate){return}
$avd="$root\avd\FW3Lab.avd"
function Complete-NewAospPreparation {
    if(!$Minigbm){return}
    $pending=Test-Path -LiteralPath "$avd\fw3-provision-pending"
    $hasData=(Test-Path -LiteralPath "$avd\userdata-qemu.img") -or
             (Test-Path -LiteralPath "$avd\userdata-qemu.img.qcow2")
    if(!$pending -and $hasData){return}
    $cli="$env:LOCALAPPDATA\Programs\FW3 App Player\fw3player.exe"
    if(!(Test-Path -LiteralPath $cli)){throw 'Install FW3 App Player before preparing the newly staged AOSP device'}
    & $cli --aosp prepare
    if($LASTEXITCODE){throw 'New AOSP device preparation failed. Run fw3player --aosp prepare to retry.'}
}
$config=Get-Content -LiteralPath "$avd\config.ini" -Raw
if($config -notmatch '(?m)^AvdId\s*=\s*FW3Lab\s*$' -or
   ([regex]::Matches($config,'(?m)^image\.sysdir\.1\s*=')).Count -ne 1){throw 'Unexpected AVD'}
if($config.Contains("$relative/x86_64/")){Complete-NewAospPreparation;return}
# multiinstance.lock remains on disk after a clean Quick Boot exit.
$lock=Join-Path $avd 'multiinstance.lock'
if(Test-Path -LiteralPath $lock){
    [IO.File]::Open($lock,'Open','ReadWrite','None').Dispose()
}
if((Get-Process FW3AppPlayer -ErrorAction SilentlyContinue | Where-Object MainWindowTitle -like '*AOSP Lab*') -or
   (Get-ChildItem -LiteralPath $avd -Filter '*.lock' | Where-Object Name -ne 'multiinstance.lock') -or
   (Get-CimInstance Win32_Process -Filter "Name LIKE 'qemu%' OR Name='emulator.exe'" | Where-Object CommandLine -match 'FW3Lab|5578')){
    throw 'Close AOSP Lab before switching'
}
$next="$avd.new-$([guid]::NewGuid())"
$backup="$avd.backup-$(Get-Date -Format yyyyMMddHHmmss)"
[IO.Directory]::CreateDirectory($next)|Out-Null
if($Minigbm){
    # Preserve each raw disk alongside its relative QCOW2 backing chain.
    foreach($entry in 'userdata-qemu.img','userdata-qemu.img.qcow2','encryptionkey.img','encryptionkey.img.qcow2','data'){
        $source=Join-Path $avd $entry
        if(Test-Path -LiteralPath $source){
            Copy-Item -LiteralPath $source -Destination $next -Recurse -Force
        }
    }
    if((Test-Path -LiteralPath "$avd\fw3-provision-pending") -or
        (!(Test-Path -LiteralPath "$avd\userdata-qemu.img") -and !(Test-Path -LiteralPath "$avd\userdata-qemu.img.qcow2"))){
        [IO.File]::WriteAllText("$next\fw3-provision-pending",'')
    }
}
$config=$config -replace '(?m)^image\.sysdir\.1[^\r\n]*',"image.sysdir.1 = $relative/x86_64/"
[IO.File]::WriteAllText("$next\config.ini",$config)
[IO.Directory]::Move($avd,$backup)
try{[IO.Directory]::Move($next,$avd)}catch{[IO.Directory]::Move($backup,$avd);throw}
Write-Output "Preserved prior lab in $backup"
Complete-NewAospPreparation
