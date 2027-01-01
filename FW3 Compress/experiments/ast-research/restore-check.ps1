param(
    [string]$Archive = (Join-Path ([Environment]::GetFolderPath('MyDocuments')) 'FW3 Data/FW3 Compress/AST Bench/research1075')
)
$ErrorActionPreference='Stop'
$Results=Join-Path $PSScriptRoot 'results'
$Known=@{
    1911='9F8484DE7C5EA4899A8F8011284689CDDEC448A635B38ED57D9EEE9D883B1A2E'
    1916='2D3787186B252734EE628E87C5EB231F1161C5C99D5ADA19437A8677B03A1FF0'
    1920='1E80EBDC1E3ABEC1902F5D504C8A0420ECE187AFE7132CCB4D11C673007E6AC4'
    1926='A38C123AB03ADA8B5658D8F6A8F8112E315C50902D2B2F164AC27B022D2539E1'
}
$Engines=@{
    1916=1911,1916
    1917=1911,1916
    1918=1911,1916
    1919=1911
    1920=1911,1920
    1921=1911,1920
    1922=1911,1920
    1923=1911,1920
    1924=1920
    1925=1911,1920
    1926=1911,1926
    1927=1911,1926
}
function Assert-RestoreArtifact([string]$File,[string]$Expected){
    if((Get-FileHash -LiteralPath $File).Hash -ne $Expected){throw "Mismatch $File"}
}
foreach($Id in $Engines.Keys | Sort-Object){
    $Folder=Join-Path $Archive $Id
    $Files=@("$Id.csv")
    if($Id -eq 1925){$Files+='hold1925.csv'}
    foreach($File in $Files){
        Assert-RestoreArtifact "$Folder/$File" (Get-FileHash -LiteralPath "$Results/$File").Hash
    }
    foreach($Engine in $Engines[$Id]){
        Assert-RestoreArtifact "$Folder/duo$Engine.dll" $Known[$Engine]
    }
    Write-Output "$Id archived"
}
py -B "$PSScriptRoot/restore-check.py" $Results
if($LASTEXITCODE){throw 'Profiler or command comparison failed'}
py -B "$PSScriptRoot/joint-batch.py" "$Results/1921.csv"
if($LASTEXITCODE){throw '1921 validation failed'}
py -B "$PSScriptRoot/match-proof.py" $Results restore
if($LASTEXITCODE){throw 'Frame, memory, edge or input validation failed'}
Assert-RestoreArtifact "$Results/1926.csv" (Get-FileHash "$Results/1911.csv").Hash
py -B "$PSScriptRoot/match-mix.py" "$Results/1927.csv"
if($LASTEXITCODE){throw 'Reader mix failed'}
Write-Output 'Verified 1916 through 1927'
