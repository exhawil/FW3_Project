param([string]$LogPath, [switch]$SkipShortcut)
$ErrorActionPreference = 'Stop'
$dir = $PSScriptRoot
$certificate = Join-Path $dir 'FW3-local-dev.cer'
$package = Join-Path $dir 'FW3ContextMenu.msix'
$expectedThumbprint = 'E906AB9882F35B9A5D17009026718FB0DBD66F19'
$log = if ($LogPath) { $LogPath } else { Join-Path $dir 'install.log' }
$addedTrust = $false
$oldDir = (Get-ItemProperty -LiteralPath 'HKCU:\Software\FW3Compress' -Name InstallDir -ErrorAction SilentlyContinue).InstallDir
try {
    $cert = [Security.Cryptography.X509Certificates.X509Certificate2]::new($certificate)
    if ($cert.Thumbprint -ne $expectedThumbprint) { throw 'The signing certificate fingerprint does not match.' }
    $sig = Get-AuthenticodeSignature -LiteralPath $package
    if (!$sig.SignerCertificate -or $sig.SignerCertificate.Thumbprint -ne $expectedThumbprint) { throw 'The menu package signer does not match.' }
    $storePath = 'Cert:\LocalMachine\TrustedPeople\' + $expectedThumbprint
    if (!(Test-Path -LiteralPath $storePath)) {
        Import-Certificate -FilePath $certificate -CertStoreLocation 'Cert:\LocalMachine\TrustedPeople' | Out-Null
        $addedTrust = $true
    }
    $verified = Get-AuthenticodeSignature -LiteralPath $package
    if ($verified.Status -ne 'Valid' -or $verified.SignerCertificate.Thumbprint -ne $expectedThumbprint) { throw "Package signature verification failed: $($verified.StatusMessage)" }
    New-Item -Path 'HKCU:\Software\FW3Compress' -Force | Out-Null
    Set-ItemProperty -LiteralPath 'HKCU:\Software\FW3Compress' -Name InstallDir -Value $dir
    $previous = Get-AppxPackage -Name 'FW3Compress.ContextMenu'
    if (!$previous -or $previous.Version.ToString() -ne '1.0.8.0' -or $oldDir -ne $dir) {
        Add-AppxPackage -Path $package -ExternalLocation $dir -ErrorAction Stop
    }
    $installed = Get-AppxPackage -Name 'FW3Compress.ContextMenu'
    if (!$installed -or $installed.Status -ne 'Ok') { throw 'The context menu package was not registered successfully.' }
    $base = 'HKCU:\Software\Classes'
foreach ($class in @('*','Directory')) {
  $key = Join-Path $base "$class\shell\FW3Split"
  if (Test-Path -LiteralPath $key) { Remove-Item -LiteralPath $key -Recurse -Force }
}
    $caps='HKCU:\Software\FW3Compress\Capabilities'
    New-Item -Path "$caps\FileAssociations" -Force | Out-Null
    Set-ItemProperty -LiteralPath $caps -Name ApplicationName -Value 'FW3 Compress'
    Set-ItemProperty -LiteralPath $caps -Name ApplicationDescription -Value 'FW3 Compress archive viewer'
    New-Item -Path 'HKCU:\Software\RegisteredApplications' -Force | Out-Null
    Set-ItemProperty -LiteralPath 'HKCU:\Software\RegisteredApplications' -Name 'FW3 Compress' -Value 'Software\FW3Compress\Capabilities'
    Remove-ItemProperty -LiteralPath 'HKCU:\Software\Classes\.fw3\OpenWithProgids' -Name 'FW3Compress.fw3' -ErrorAction SilentlyContinue
    Remove-ItemProperty -LiteralPath "$caps\FileAssociations" -Name '.fw3' -ErrorAction SilentlyContinue
    Remove-Item -LiteralPath 'HKCU:\Software\Classes\FW3Compress.fw3' -Recurse -Force -ErrorAction SilentlyContinue
    Remove-ItemProperty -LiteralPath 'HKCU:\Software\FW3Compress' -Name 'GpuChunks' -ErrorAction SilentlyContinue
    foreach($ext in @('zip','7z','rar')){
        $id="FW3Compress.$ext";$class="HKCU:\Software\Classes\$id"
        New-Item -Path "$class\shell\open\command" -Force | Out-Null
        New-Item -Path "$class\DefaultIcon" -Force | Out-Null
        Set-Item -LiteralPath $class -Value "FW3 Compress $ext archive"
        $iconFile="$ext.ico"
        Set-Item -LiteralPath "$class\DefaultIcon" -Value (Join-Path $dir $iconFile)
        Set-Item -LiteralPath "$class\shell\open\command" -Value ('"{0}" view "%1"' -f (Join-Path $dir 'FW3Compress.exe'))
        $openWith="HKCU:\Software\Classes\.$ext\OpenWithProgids"
        New-Item -Path $openWith -Force | Out-Null
        New-ItemProperty -LiteralPath $openWith -Name $id -Value '' -PropertyType String -Force | Out-Null
        Set-ItemProperty -LiteralPath "$caps\FileAssociations" -Name ".$ext" -Value $id
    }
    foreach($ext in @('001','z01','z001')){
        $openWith="HKCU:\Software\Classes\.$ext\OpenWithProgids"
        New-Item -Path $openWith -Force | Out-Null
        New-ItemProperty -LiteralPath $openWith -Name 'FW3Compress.zip' -Value '' -PropertyType String -Force | Out-Null
        Set-ItemProperty -LiteralPath "$caps\FileAssociations" -Name ".$ext" -Value 'FW3Compress.zip'
    }
    foreach ($ext in @('zip','7z','rar')) {
        $key = "HKCU:\Software\Classes\.$ext\DefaultIcon"
        $backup = "HKCU:\Software\FW3Compress\IconBackup\$ext"
        if (!(Test-Path -LiteralPath $backup)) {
            $previousIcon = if (Test-Path -LiteralPath $key) { (Get-Item -LiteralPath $key).GetValue('') } else { $null }
            New-Item -Path $backup -Force | Out-Null
            Set-ItemProperty -LiteralPath $backup -Name Existed -Value ([int]($null -ne $previousIcon))
            if ($null -ne $previousIcon) { Set-ItemProperty -LiteralPath $backup -Name Value -Value $previousIcon }
        }
        New-Item -Path $key -Force | Out-Null
        Set-Item -LiteralPath $key -Value (Join-Path $dir "$ext.ico")
        # Windows 11 may prefer the current default handler's ProgID icon.
        # Override it only when it is not shared by another selected file type.
        $fileExtRoot='HKCU:\Software\Microsoft\Windows\CurrentVersion\Explorer\FileExts'
        $prog=(Get-ItemProperty -LiteralPath "$fileExtRoot\.$ext\UserChoice" -Name ProgId -ErrorAction SilentlyContinue).ProgId
        if ($prog) {
            $shared=@(Get-ChildItem -LiteralPath $fileExtRoot | Where-Object {
                $_.PSChildName -ne ".$ext" -and (Get-ItemProperty -LiteralPath (Join-Path $_.PSPath 'UserChoice') -Name ProgId -ErrorAction SilentlyContinue).ProgId -eq $prog
            })
            if ($shared.Count -eq 0) {
                $classKey="HKCU:\Software\Classes\$prog\DefaultIcon"
                $classBackup=Join-Path $backup 'ActiveProgId'
                if ((Test-Path -LiteralPath $classBackup) -and (Get-ItemProperty -LiteralPath $classBackup).ProgId -ne $prog) { $classBackup="HKCU:\Software\FW3Compress\IconBackup\Classes\$prog" }
                if (!(Test-Path -LiteralPath $classBackup)) {
                    $prior=if(Test-Path -LiteralPath $classKey){(Get-Item -LiteralPath $classKey).GetValue('',$null,'DoNotExpandEnvironmentNames')}else{$null}
                    $kind=if($null -ne $prior){(Get-Item -LiteralPath $classKey).GetValueKind('').ToString()}else{'String'}
                    New-Item -Path $classBackup -Force | Out-Null
                    Set-ItemProperty -LiteralPath $classBackup -Name ProgId -Value $prog
                    Set-ItemProperty -LiteralPath $classBackup -Name Existed -Value ([int]($null -ne $prior))
                    Set-ItemProperty -LiteralPath $classBackup -Name Kind -Value $kind
                    if($null -ne $prior){Set-ItemProperty -LiteralPath $classBackup -Name Value -Value $prior}
                }
                New-Item -Path $classKey -Force | Out-Null
                Set-Item -LiteralPath $classKey -Value (Join-Path $dir "$ext.ico")
            }
        }
    }
    Add-Type -TypeDefinition 'using System; using System.Runtime.InteropServices; public static class FW3ShellNotify { [DllImport("shell32.dll")] public static extern void SHChangeNotify(uint a, uint b, IntPtr c, IntPtr d); }'
    if (!$SkipShortcut) {
    $programs = [Environment]::GetFolderPath('Programs', 'Create')
    $shortcutPath = Join-Path $programs 'FW3 Compress.lnk'
    $shell = New-Object -ComObject WScript.Shell
    $shortcut = $shell.CreateShortcut($shortcutPath)
    $shortcut.TargetPath = Join-Path $dir 'FW3Compress.exe'
    $shortcut.Arguments = ''
    $shortcut.WorkingDirectory = $dir
    $shortcut.IconLocation = "$($shortcut.TargetPath),0"
    $shortcut.Save()
    }
    $legacyHelper = Join-Path $dir '7z.exe'
    if (!$SkipShortcut -and (Test-Path -LiteralPath $legacyHelper -PathType Leaf) -and
        (Get-FileHash -LiteralPath $legacyHelper).Hash -eq 'DC0493429FE28136FCB177A0E77C9875CBB3B0BFF5F2F8EEBA4DF302E98CEF76') {
        Remove-Item -LiteralPath $legacyHelper -Force
    }
    [FW3ShellNotify]::SHChangeNotify(0x08000000,0,[IntPtr]::Zero,[IntPtr]::Zero)
    "Installed: $($installed.PackageFullName)`r`nDirectory: $dir" | Set-Content -LiteralPath $log -Encoding UTF8
    exit 0
} catch {
    $failure = $_ | Out-String
    try {
        if ($null -ne $oldDir) { Set-ItemProperty -LiteralPath 'HKCU:\Software\FW3Compress' -Name InstallDir -Value $oldDir }
        else { Remove-ItemProperty -LiteralPath 'HKCU:\Software\FW3Compress' -Name InstallDir -ErrorAction SilentlyContinue }
        if ($addedTrust) { Remove-Item -LiteralPath $storePath -Force -ErrorAction Stop }
    } catch { $failure += "`r`nRollback error: " + ($_ | Out-String) }
    $failure | Set-Content -LiteralPath $log -Encoding UTF8
    exit 1
}

