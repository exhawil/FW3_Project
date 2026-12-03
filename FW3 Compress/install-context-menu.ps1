$ErrorActionPreference = 'Stop'
$gui = Join-Path $PSScriptRoot 'FW3Compress.exe'
if (-not (Test-Path -LiteralPath $gui)) { throw 'FW3Compress.exe가 스크립트와 같은 폴더에 있어야 합니다.' }
$base = 'HKCU:\Software\Classes'
foreach ($class in @('*', 'Directory')) {
  $key = Join-Path $base "$class\shell\FW3Compress"
  New-Item -Path "$key\command" -Force | Out-Null
  Set-Item -LiteralPath $key -Value '압축하기'
  Set-Item -LiteralPath "$key\command" -Value ('"{0}" compress "%1"' -f $gui)
}
foreach ($class in @('*','Directory')) {
  $key = Join-Path $base "$class\shell\FW3Split"
  if (Test-Path -LiteralPath $key) { Remove-Item -LiteralPath $key -Recurse -Force }
}
foreach ($ext in @('zip','7z','rar')) {
  $key = Join-Path $base "SystemFileAssociations\.$ext\shell\FW3Extract"
  New-Item -Path "$key\command" -Force | Out-Null
  Set-Item -LiteralPath $key -Value '압축풀기'
  Set-Item -LiteralPath "$key\command" -Value ('"{0}" extract "%1"' -f $gui)
}
Write-Host '현재 사용자에 대한 메뉴를 등록했습니다. Windows 11에서는 더 많은 옵션 표시에 나타날 수 있습니다.'
