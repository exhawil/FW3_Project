param(
    [string]$Archive = (Join-Path ([Environment]::GetFolderPath('MyDocuments')) 'FW3 Data/FW3 Compress/AST Bench/research1075')
)
$ErrorActionPreference='Stop'
$Results=Join-Path $PSScriptRoot 'results'
$Known=@{
    1835='2BE6EB6533B4E653D77C5A7BD8991FF0C11B371DDEE6B19FE4F7ADAAA8702A55'
    1860='9B9FCDBD1C0CDC327888E0B59EA6B5ED2EE26ECDF4A140FD6503CED1AAABEB4C'
    1868='BE190676501E2FBB6DA699E0ECED34512E457A563D2275D6F3C3A15B3F518A6C'
    1870='56F02EA9FE88EF38FC1FD19988AD1B5255BED684DEEAF8B16A6762F210F9FD8A'
}
$Engines=@{
    1863=1860
    1864=1860
    1865=1835
    1866=1860
    1867=1860
    1868=1860,1868
    1869=1860,1868
    1870=1868,1870
    1871=1860,1870
    1872=1860,1868,1870
    1873=1868,1870
    1874=1860,1868,1870
}
function Assert-JointArtifact([string]$File,[string]$Expected){
    if((Get-FileHash -LiteralPath $File).Hash -ne $Expected){throw "Mismatch $File"}
}
foreach($Id in 1863..1875){
    $Folder=Join-Path $Archive $Id
    $Files=@("$Id.csv")
    if($Id -in 1865,1866){$Files+="$Id.counts"}
    if($Id -eq 1872){$Files+='hold1872.csv'}
    foreach($File in $Files){
        Assert-JointArtifact "$Folder/$File" (Get-FileHash -LiteralPath "$Results/$File").Hash
    }
    foreach($Engine in $Engines[$Id]){
        Assert-JointArtifact "$Folder/duo$Engine.dll" $Known[$Engine]
    }
    Write-Output "$Id archived"
}
foreach($Script in 'joint-check','joint-proof'){
    py -B "$PSScriptRoot/$Script.py" $Results
    if($LASTEXITCODE){throw "Validation failed $Script"}
}
foreach($Id in 1869,1871){
    py -B "$PSScriptRoot/joint-batch.py" "$Results/$Id.csv"
    if($LASTEXITCODE){throw "Batch verification failed $Id"}
}
Write-Output 'Verified 1863 through 1875'
