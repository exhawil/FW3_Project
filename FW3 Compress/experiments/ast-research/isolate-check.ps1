param(
    [string]$Archive = (Join-Path ([Environment]::GetFolderPath('MyDocuments')) 'FW3 Data/FW3 Compress/AST Bench/research1075')
)
$ErrorActionPreference='Stop'
$Results=Join-Path $PSScriptRoot 'results'
$Known=@{
    1911='9F8484DE7C5EA4899A8F8011284689CDDEC448A635B38ED57D9EEE9D883B1A2E'
    1920='1E80EBDC1E3ABEC1902F5D504C8A0420ECE187AFE7132CCB4D11C673007E6AC4'
    1928='3D167361F4A41A3414A788A7947CA0C5BE326204C36D8484FCCCA114C866DE40'
    1929='D171D1A3AF74841D64D96E9A8188D6B4EA137D2968DAA26C2BCC0519C3C1ACD9'
}
$All=1911,1920,1928,1929
$Engines=@{
    1928=1911,1928
    1929=1911,1929
    1930=$All
    1931=$All
    1932=$All
    1933=1911,1928,1929
    1934=$All
    1935=1929
    1936=1911,1929
}
function Assert-RestoreArtifact([string]$File,[string]$Expected){
    if((Get-FileHash -LiteralPath $File).Hash -ne $Expected){throw "Mismatch $File"}
}
foreach($Id in $Engines.Keys | Sort-Object){
    $Folder=Join-Path $Archive $Id
    $Files=@("$Id.csv")
    if($Id -eq 1936){$Files+='hold1936.csv'}
    foreach($File in $Files){
        Assert-RestoreArtifact "$Folder/$File" (Get-FileHash -LiteralPath "$Results/$File").Hash
    }
    foreach($Engine in $Engines[$Id]){
        Assert-RestoreArtifact "$Folder/duo$Engine.dll" $Known[$Engine]
    }
    Write-Output "$Id archived"
}
$Sections=py -B "$PSScriptRoot/code-sections.py" "$Archive/1932"
if($LASTEXITCODE -or (Compare-Object (Get-Content "$Results/1932.csv") $Sections -SyncWindow 0)){throw 'Linked code mismatch'}
foreach($Id in 1930,1931){
    py -B "$PSScriptRoot/match-mix.py" "$Results/$Id.csv"
    if($LASTEXITCODE){throw "Invalid batch $Id"}
}
py -B "$PSScriptRoot/match-proof.py" $Results isolate
if($LASTEXITCODE){throw 'Frame, memory, edge or input validation failed'}
py -B "$PSScriptRoot/isolate-progress.py"
if($LASTEXITCODE){throw 'Development size reconciliation failed'}
Write-Output 'Verified 1928 through 1936'
