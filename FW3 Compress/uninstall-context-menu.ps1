$base = 'HKCU:\Software\Classes'
foreach ($key in @('*\shell\FW3Compress','Directory\shell\FW3Compress','*\shell\FW3Split','Directory\shell\FW3Split','SystemFileAssociations\.zip\shell\FW3Extract','SystemFileAssociations\.7z\shell\FW3Extract','SystemFileAssociations\.rar\shell\FW3Extract')) {
  $path = Join-Path $base $key
  if (Test-Path -LiteralPath $path) { Remove-Item -LiteralPath $path -Recurse -Force }
}
Write-Host 'FW3 Compress 메뉴를 제거했습니다.'
