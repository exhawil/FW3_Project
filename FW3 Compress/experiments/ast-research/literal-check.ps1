param(
    [string]$Archive = (Join-Path ([Environment]::GetFolderPath('MyDocuments')) 'FW3 Data/FW3 Compress/AST Bench/research1075')
)
$ErrorActionPreference='Stop'
$Results=Join-Path $PSScriptRoot 'results'
$Known=@{
    1929='D171D1A3AF74841D64D96E9A8188D6B4EA137D2968DAA26C2BCC0519C3C1ACD9'
    1937='78F688D55A5DBDC81F1F70F0F2865427887E7196A3F667EE7E03EFD6D52D46ED'
    1940='6926EA54322FEF66C8A2D42350DCEC23D31C437BC090C9118A7F9F32DCB6E119'
}
$Engines=@{
    1937=1929,1937
    1938=1929
    1939=1929
    1940=1929,1940
    1941=1929,1940
    1942=1929
    1943=1929,1940
    1944=1929,1940
    1945=1929,1940
}
function Assert-RestoreArtifact([string]$File,[string]$Expected){
    if((Get-FileHash -LiteralPath $File).Hash -ne $Expected){throw "Mismatch $File"}
}
foreach($Id in $Engines.Keys | Sort-Object){
    $Folder=Join-Path $Archive $Id
    $Files=@("$Id.csv")
    if($Id -eq 1945){$Files+='hold1945.csv'}
    foreach($File in $Files){
        Assert-RestoreArtifact "$Folder/$File" (Get-FileHash -LiteralPath "$Results/$File").Hash
    }
    foreach($Engine in $Engines[$Id]){
        Assert-RestoreArtifact "$Folder/duo$Engine.dll" $Known[$Engine]
    }
    Write-Output "$Id archived"
}
py -B "$PSScriptRoot/literal-timing.py" $Results
if($LASTEXITCODE){throw 'Decoder accounting failed'}
foreach($Id in 1938,1939){
    py -B "$PSScriptRoot/literal-batch.py" $Results $Id
    if($LASTEXITCODE){throw "Invalid section replay $Id"}
}
py -B "$PSScriptRoot/joint-batch.py" "$Results/1941.csv"
if($LASTEXITCODE){throw 'Whole codec batch failed'}
py -B "$PSScriptRoot/match-proof.py" $Results literal
if($LASTEXITCODE){throw 'Frame, memory, edge or input validation failed'}
Write-Output 'Verified 1937 through 1945'
