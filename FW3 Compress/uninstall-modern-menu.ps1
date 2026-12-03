$ErrorActionPreference = 'Stop'
Get-AppxPackage -Name 'FW3Compress.ContextMenu' | Remove-AppxPackage
Write-Host '현재 사용자의 FW3 Compress 메뉴 패키지를 제거했습니다.'
Write-Host '개발용 인증서 신뢰는 별도로 제거해야 합니다. 인증서 지문: E906AB9882F35B9A5D17009026718FB0DBD66F19'
