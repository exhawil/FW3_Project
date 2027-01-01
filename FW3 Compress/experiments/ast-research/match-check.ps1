param(
    [string]$Archive = (Join-Path ([Environment]::GetFolderPath('MyDocuments')) 'FW3 Data/FW3 Compress/AST Bench/research1075')
)
$ErrorActionPreference='Stop'
$Results=Join-Path $PSScriptRoot 'results'
$Known=@{
    1860='9B9FCDBD1C0CDC327888E0B59EA6B5ED2EE26ECDF4A140FD6503CED1AAABEB4C'
    1890='CEF8C8D454465EC326B6FD0F3BA816DC533D3BF8AD185891DB9D5FE1BED138B9'
    1892='E96204D6649AD3940AD2277017D4F3FD10D424DA7F1D41D6D0B7BC809BA3114E'
    1894='C81622C0C2A3D6AD0B379E39C1F6DC4FCD683937849A3AAB29E71013AE35A7B3'
    1900='2CC630002229DA33AFD496250C7DC641F70FAEAB970DD2E0254D30BE1A5E5260'
}
$Engines=@{
    1890=1860,1890
    1891=1860,1890
    1892=1860,1892
    1894=1860,1894
    1895=1860,1894
    1896=1860,1890,1894
    1897=1860,1890,1894
    1898=1860,1890
    1899=1860,1894
    1900=1860,1900
    1901=1860,1900
    1902=1860,1900
    1903=1860,1900
    1904=1860,1900
    1905=1860,1894
}
function Assert-MatchArtifact([string]$File,[string]$Expected){
    if((Get-FileHash -LiteralPath $File).Hash -ne $Expected){throw "Mismatch $File"}
}
foreach($Id in 1890..1905){
    $Folder=Join-Path $Archive $Id
    $Files=@("$Id.csv")
    if($Id -in 1898,1899){$Files+='hold1898.csv'}
    if($Id -in 1904,1905){$Files+='hold1904.csv'}
    foreach($File in $Files){
        Assert-MatchArtifact "$Folder/$File" (Get-FileHash -LiteralPath "$Results/$File").Hash
    }
    foreach($Engine in $Engines[$Id]){
        Assert-MatchArtifact "$Folder/duo$Engine.dll" $Known[$Engine]
    }
    Write-Output "$Id archived"
}
py -B "$PSScriptRoot/match-screen.py" "$Results/1892.csv"
if($LASTEXITCODE){throw 'Screen validation failed'}
py -B "$PSScriptRoot/match-proof.py" $Results
if($LASTEXITCODE){throw 'Frame and holdout validation failed'}
foreach($Id in 1891,1895,1901){
    py -B "$PSScriptRoot/joint-batch.py" "$Results/$Id.csv"
    if($LASTEXITCODE){throw "Batch verification failed $Id"}
}
Write-Output 'Verified 1890 through 1905'
