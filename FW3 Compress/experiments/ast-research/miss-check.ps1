param(
    [string]$Archive = (Join-Path ([Environment]::GetFolderPath('MyDocuments')) 'FW3 Data/FW3 Compress/AST Bench/research1075')
)
$ErrorActionPreference='Stop'
$Results=Join-Path $PSScriptRoot 'results'
$Validators=@{
    1832='miss-audit'
    1833='miss-audit'
    1834='route-screen'
    1839='stride-batch'
    1840='ticket-check'
    1841='finish-proof'
    1847='scout-edge'
    1848='ticket-check'
    1849='miss-phase'
    1850='miss-text'
    1851='miss-hybrid'
    1852='miss-replay'
}
$Known=@{
    1818='948E411D2FA7C0C94224CA88E0D4ADD026992BB00DCF705EF4010F4D5DE37868'
    1832='3C63DC5886C32C1BDB3086350B380743C7B9205BCEEE6BF6B4FDBE21DE2219BC'
    1833='1E5EDDF8BEDE7D468262AA7D15A45DA27EBBBD39FA1BA37187164E808806D079'
    1834='EA74ECEC5ECD461FE0C3A29D6CAE1407CB0752260A4055C3BAED1CFFABDEB16F'
    1835='2BE6EB6533B4E653D77C5A7BD8991FF0C11B371DDEE6B19FE4F7ADAAA8702A55'
    1836='E13693641B7F0499E88DE5EEABC96390361CB2620694D16F4B4A8E75E558374C'
    1849='A8D5A71FE0E3D496A12EAC5FDC81596EB8773F029846A3E2FD13BB9E4B27DA3B'
}
foreach($Id in 1832..1852){
    $Folder=Join-Path $Archive $Id
    $Path=Join-Path $Results "$Id.csv"
    $Verifier=if($Validators.ContainsKey($Id)){ $Validators[$Id] }
              elseif($Id -ge 1842){ 'stride-panel' }
              else{ 'stride-check' }
    if((Get-FileHash -LiteralPath $Path).Hash -ne (Get-FileHash -LiteralPath "$Folder/$Id.csv").Hash){
        throw "CSV mismatch $Id"
    }
    $Dlls=if($Id -le 1836){ 1818,$Id }
          elseif($Id -in 1849,1852){ 1835,1849 }
          elseif($Id -eq 1850){ 1818,1833,1835,1836 }
          else{ 1818,1835,1836 }
    foreach($Engine in $Dlls){
        if((Get-FileHash -LiteralPath "$Folder/duo$Engine.dll").Hash -ne $Known[$Engine]){
            throw "Engine mismatch $Id $Engine"
        }
    }
    py -B "$PSScriptRoot/$Verifier.py" $Path | Out-Null
    if($LASTEXITCODE){throw "Invalid result $Id"}
    Write-Output "$Id verified"
}
py -B "$PSScriptRoot/scout-study.py" $Results miss bench frames panels eff
if($LASTEXITCODE){throw 'Study verification failed'}
py -B "$PSScriptRoot/miss-routes.py" $Results 1840 1848
if($LASTEXITCODE){throw 'Route verification failed'}
