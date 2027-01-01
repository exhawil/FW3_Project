param(
    [string]$Archive = (Join-Path ([Environment]::GetFolderPath('MyDocuments')) 'FW3 Data/FW3 Compress/AST Bench/research1075')
)
$ErrorActionPreference='Stop'
$Results=Join-Path $PSScriptRoot 'results'
$Known=@{
    1860='9B9FCDBD1C0CDC327888E0B59EA6B5ED2EE26ECDF4A140FD6503CED1AAABEB4C'
    1876='69D891793DB84EC6EE7BE66D8C01958F5836CC2AF09418F0ED6B0E1B9363E0E8'
    1879='264CA486ACC4A4320F85C05AC4C6F6EF5BDCD0341DC0A22171C4B5EBBFBB54F6'
    1881='FC9CA77A317D6589061FDF5209641EBA141437B94AFE7B9F872DD8F51D80CDFC'
    1883='B9CDF040EB5D8C8103071C16DB31C4B89F685D1E33B1293844510CEFC0464853'
}
$Engines=@{
    1876=1860,1876
    1877=1860,1876
    1878=1860
    1879=1860,1879
    1880=1860,1879
    1881=1860,1881
    1882=1860,1881
    1883=1860,1883
    1884=1860,1883
    1886=1879,1881,1883
    1887=1860,1879,1881,1883
    1888=1860,1879,1881
}
function Assert-ChannelArtifact([string]$File,[string]$Expected){
    if((Get-FileHash -LiteralPath $File).Hash -ne $Expected){throw "Mismatch $File"}
}
foreach($Id in 1876..1889){
    $Folder=Join-Path $Archive $Id
    $Files=@("$Id.csv")
    if($Id -eq 1888){$Files+='hold1888.csv'}
    foreach($File in $Files){
        Assert-ChannelArtifact "$Folder/$File" (Get-FileHash -LiteralPath "$Results/$File").Hash
    }
    foreach($Engine in $Engines[$Id]){
        Assert-ChannelArtifact "$Folder/duo$Engine.dll" $Known[$Engine]
    }
    Write-Output "$Id archived"
}
foreach($Script in 'channel-cost','channel-proof'){
    py -B "$PSScriptRoot/$Script.py" $Results
    if($LASTEXITCODE){throw "Validation failed $Script"}
}
foreach($Id in 1877,1880,1882,1884){
    py -B "$PSScriptRoot/joint-batch.py" "$Results/$Id.csv"
    if($LASTEXITCODE){throw "Batch verification failed $Id"}
}
Write-Output 'Verified 1876 through 1889'
