param([string]$InstallDirectory = $PSScriptRoot)

$ErrorActionPreference = 'Stop'
$InstallDirectory = [IO.Path]::GetFullPath($InstallDirectory).TrimEnd('\')
$registered = (Get-ItemProperty -LiteralPath 'HKCU:\Software\FW3Compress' -Name InstallDir -ErrorAction SilentlyContinue).InstallDir
if ($registered -and [IO.Path]::GetFullPath($registered).TrimEnd('\') -ne $InstallDirectory) {
    throw "등록된 설치 경로와 일치하지 않습니다. 등록된 경로: $registered"
}

function Restore-DefaultIcon($Path, $Saved, [string[]]$OwnedPaths) {
    $name = $Path.Substring('HKCU:\'.Length)
    $user = [Microsoft.Win32.Registry]::CurrentUser
    $raw = [Microsoft.Win32.RegistryValueOptions]::DoNotExpandEnvironmentNames
    $read = $user.OpenSubKey($name)
    if (!$read) { return }
    try { $current = $read.GetValue('', $null, $raw) }
    finally { $read.Dispose() }
    if ($OwnedPaths -notcontains $current) { return }

    $rights = [System.Security.AccessControl.RegistryRights]::QueryValues -bor [System.Security.AccessControl.RegistryRights]::SetValue
    $write = $user.OpenSubKey($name, [Microsoft.Win32.RegistryKeyPermissionCheck]::ReadWriteSubTree, $rights)
    if (!$write) { return }
    try {
        if ($OwnedPaths -notcontains $write.GetValue('', $null, $raw)) { return }
        if ($Saved.Existed) {
            $kind = if ($Saved.Kind) { [Enum]::Parse([Microsoft.Win32.RegistryValueKind], $Saved.Kind) }
                    else { [Microsoft.Win32.RegistryValueKind]::String }
            $write.SetValue('', $Saved.Value, $kind)
        } else {
            $write.DeleteValue('', $false)
        }
    } finally { $write.Dispose() }
}

Get-AppxPackage -Name 'FW3Compress.ContextMenu' | Remove-AppxPackage
foreach($ext in @('001','z01','z001')){
  $key="HKCU:\Software\Classes\.$ext\OpenWithProgids"
  if(Test-Path -LiteralPath $key){Remove-ItemProperty -LiteralPath $key -Name 'FW3Compress.zip' -ErrorAction SilentlyContinue}
}
foreach($ext in @('zip','7z','rar','fw3')){
  $id="FW3Compress.$ext";$openWith="HKCU:\Software\Classes\.$ext\OpenWithProgids"
  if(Test-Path -LiteralPath $openWith){Remove-ItemProperty -LiteralPath $openWith -Name $id -ErrorAction SilentlyContinue}
  $class="HKCU:\Software\Classes\$id"
  if(Test-Path -LiteralPath $class){Remove-Item -LiteralPath $class -Recurse -Force}
}
Remove-ItemProperty -LiteralPath 'HKCU:\Software\RegisteredApplications' -Name 'FW3 Compress' -ErrorAction SilentlyContinue
foreach ($ext in @('zip','7z','rar')) {
  $key = "HKCU:\Software\Classes\.$ext\DefaultIcon"; $backup = "HKCU:\Software\FW3Compress\IconBackup\$ext"
  $own = Join-Path $InstallDirectory "$ext.ico"
  if (Test-Path -LiteralPath $backup) {
    Restore-DefaultIcon $key (Get-ItemProperty -LiteralPath $backup) $own
  }
  $classBackup=Join-Path $backup 'ActiveProgId'
  if (Test-Path -LiteralPath $classBackup) {
    $saved = Get-ItemProperty -LiteralPath $classBackup
    Restore-DefaultIcon "HKCU:\Software\Classes\$($saved.ProgId)\DefaultIcon" $saved $own
  }
}
$classBackups='HKCU:\Software\FW3Compress\IconBackup\Classes'
if (Test-Path -LiteralPath $classBackups) {
  $icons = @('zip','7z','rar') | ForEach-Object { Join-Path $InstallDirectory "$_.ico" }
  foreach ($entry in (Get-ChildItem -LiteralPath $classBackups)) {
    $saved = Get-ItemProperty -LiteralPath $entry.PSPath
    Restore-DefaultIcon "HKCU:\Software\Classes\$($saved.ProgId)\DefaultIcon" $saved $icons
  }
}
$programs = [Environment]::GetFolderPath('Programs')
$shortcutPath = Join-Path $programs 'FW3 Compress.lnk'
if (Test-Path -LiteralPath $shortcutPath -PathType Leaf) {
    $shell = New-Object -ComObject WScript.Shell
    if ($shell.CreateShortcut($shortcutPath).TargetPath -eq (Join-Path $InstallDirectory 'FW3Compress.exe')) {
        Remove-Item -LiteralPath $shortcutPath
    }
}
foreach ($name in @('IconBackup', 'Capabilities')) {
    $key = "HKCU:\Software\FW3Compress\$name"
    if (Test-Path -LiteralPath $key) { Remove-Item -LiteralPath $key -Recurse -Force }
}
Remove-ItemProperty -LiteralPath 'HKCU:\Software\FW3Compress' -Name InstallDir -ErrorAction SilentlyContinue
Write-Host '현재 사용자 메뉴를 제거했습니다. 프로그램 파일과 컴퓨터의 개발용 인증서는 자동 삭제하지 않습니다.'
Write-Host '인증서 지문: E906AB9882F35B9A5D17009026718FB0DBD66F19'
