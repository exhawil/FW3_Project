param(
    [string]$Archive = (Join-Path ([Environment]::GetFolderPath('MyDocuments')) 'FW3 Data/FW3 Compress/AST Bench/research1075')
)
$ErrorActionPreference='Stop'
$Results=Join-Path $PSScriptRoot 'results'
$Known=@{
    1818='948E411D2FA7C0C94224CA88E0D4ADD026992BB00DCF705EF4010F4D5DE37868'
    1835='2BE6EB6533B4E653D77C5A7BD8991FF0C11B371DDEE6B19FE4F7ADAAA8702A55'
    1854='B499EDC0126D4206FA61226767496F28F12DEF5B6D1CECF49DA4D23C4ED9B946'
    1857='F621B80051DEFF66DF780E93CA292B8CA293DF16816D238B65B901E899DBF4F7'
    1859='F0DBCD27FF138D2ECAC8F87FDFDA31AED424DE38244D71EB083E201BE609873C'
    1860='9B9FCDBD1C0CDC327888E0B59EA6B5ED2EE26ECDF4A140FD6503CED1AAABEB4C'
}
function Assert-PinArtifact([string]$File,[string]$Expected){
    if((Get-FileHash -LiteralPath $File).Hash -ne $Expected){throw "Mismatch $File"}
}
foreach($Id in 1853..1862){
    $Folder=Join-Path $Archive $Id
    $Path=Join-Path $Results "$Id.csv"
    Assert-PinArtifact "$Folder/$Id.csv" (Get-FileHash -LiteralPath $Path).Hash
    $Engines=if($Id -eq 1853){1818}
             elseif($Id -le 1856){1818,1854}
             elseif($Id -le 1858){1835,1857}
             elseif($Id -eq 1859){1835,1859}
             elseif($Id -eq 1860){1857,1860}
             elseif($Id -eq 1861){1818,1860,1835}
             else{1835,1860,1857}
    foreach($Engine in $Engines){
        Assert-PinArtifact "$Folder/duo$Engine.dll" $Known[$Engine]
    }
    if($Id -eq 1853){
        foreach($Copy in 1,2){Assert-PinArtifact "$Folder/pin1853-$Copy.dll" $Known[1818]}
        Assert-PinArtifact "$Folder/batch1851.exe" (Get-FileHash "$Archive/1851/batch1851.exe").Hash
    }
    if($Id -in 1857,1859){
        Assert-PinArtifact "$Folder/rank1849.exe" (Get-FileHash "$Archive/1849/rank1849.exe").Hash
    }
    $Verifier=if($Id -in 1853,1856){'miss-hybrid'}
              elseif($Id -in 1854,1855){'stride-check'}
              elseif($Id -eq 1858){'miss-replay'}
              elseif($Id -eq 1862){'pin-files'}
              elseif($Id -ge 1860){'pin-fixed'}
              else{'miss-phase'}
    py -B "$PSScriptRoot/$Verifier.py" $Path
    if($LASTEXITCODE){throw "Validation failed $Id"}
    Write-Output "$Id verified"
}
py -B "$PSScriptRoot/pin-compare.py" $Results
if($LASTEXITCODE){throw 'Core-class comparison failed'}
py -B "$PSScriptRoot/pin-trade.py" $Results
if($LASTEXITCODE){throw 'Command accounting failed'}
