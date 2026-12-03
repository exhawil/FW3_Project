param([switch]$TrustCertificate)
$ErrorActionPreference = 'Stop'
$dir = $PSScriptRoot
$package = Join-Path $dir 'FW3ContextMenu.msix'
$cert = Join-Path $dir 'FW3-local-dev.cer'
if (!(Test-Path -LiteralPath $package) -or !(Test-Path -LiteralPath $cert)) { throw '패키지 또는 인증서 파일이 없습니다.' }
if ($TrustCertificate) {
  $identity = [Security.Principal.WindowsIdentity]::GetCurrent()
  $principal = [Security.Principal.WindowsPrincipal]::new($identity)
  if (!$principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) { throw '인증서를 컴퓨터 저장소에 추가하려면 관리자 PowerShell이 필요합니다.' }
  Import-Certificate -FilePath $cert -CertStoreLocation 'Cert:\LocalMachine\TrustedPeople' | Out-Null
}
New-Item -Path 'HKCU:\Software\FW3Compress' -Force | Out-Null
Set-ItemProperty -Path 'HKCU:\Software\FW3Compress' -Name InstallDir -Value $dir
Add-AppxPackage -Path $package -ExternalLocation $dir
Write-Host 'FW3 Compress 기본 우클릭 메뉴 패키지가 등록되었습니다.'
Write-Host '표시되지 않으면 열려 있는 작업을 저장한 뒤 탐색기를 다시 시작하거나 로그아웃 후 로그인하세요.'
