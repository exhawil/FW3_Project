param(
    [string]$Archive = (Join-Path ([Environment]::GetFolderPath('MyDocuments')) 'FW3 Data/FW3 Compress/AST Bench/research1075')
)
$ErrorActionPreference='Stop'
$Results=Join-Path $PSScriptRoot 'results'
$Known=@{
    1860='9B9FCDBD1C0CDC327888E0B59EA6B5ED2EE26ECDF4A140FD6503CED1AAABEB4C'
    1906='93CB4630E6CEFBA7505EA54554D5A318AA11BA2B4D5FADBFE5617234809215A2'
    1908='A661094AEDE05C3FAB9E8F2361EA1986F00CF9A8FA6B2A1CD7B06CB99EA14A43'
    1909='726BEFD420B388D73961AE2DCA0C1DC9DF180EB443817D9E4219BC1377A142DA'
    1911='9F8484DE7C5EA4899A8F8011284689CDDEC448A635B38ED57D9EEE9D883B1A2E'
}
$Engines=@{
    1906=1860,1906
    1907=1860,1906
    1908=1860,1908
    1909=1860,1909
    1910=1860,1909
    1911=1860,1911
    1912=1860,1911
    1913=1860,1911
    1914=1860,1911
    1915=1860,1911
}
function Assert-MixArtifact([string]$File,[string]$Expected){
    if((Get-FileHash -LiteralPath $File).Hash -ne $Expected){throw "Mismatch $File"}
}
foreach($Id in $Engines.Keys | Sort-Object){
    $Folder=Join-Path $Archive $Id
    $Files=@("$Id.csv")
    if($Id -eq 1915){$Files+='hold1915.csv'}
    foreach($File in $Files){
        Assert-MixArtifact "$Folder/$File" (Get-FileHash -LiteralPath "$Results/$File").Hash
    }
    foreach($Engine in $Engines[$Id]){
        Assert-MixArtifact "$Folder/duo$Engine.dll" $Known[$Engine]
    }
    Write-Output "$Id archived"
}
Assert-MixArtifact "$Results/1906.csv" (Get-FileHash "$Results/1860.csv").Hash
$Bounds=@(Import-Csv "$Results/1909.csv")
if($Bounds.Count -ne 1 -or $Bounds[0].modes -ne '8' -or $Bounds[0].checks -ne '11406272'){throw 'Boundary tests'}
py -B "$PSScriptRoot/match-lines.py" $Results
if($LASTEXITCODE){throw 'Line counts'}
foreach($Id in 1907,1910){
    py -B "$PSScriptRoot/match-mix.py" "$Results/$Id.csv"
    if($LASTEXITCODE){throw "Batch verification failed $Id"}
}
py -B "$PSScriptRoot/joint-batch.py" "$Results/1912.csv"
if($LASTEXITCODE){throw '1912 validation failed'}
py -B "$PSScriptRoot/match-proof.py" $Results mix
if($LASTEXITCODE){throw 'Frame, guard, memory or fresh file audit failed'}
Write-Output 'Verified 1906 through 1915'
