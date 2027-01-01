param(
    [string]$Archive = (Join-Path ([Environment]::GetFolderPath('MyDocuments')) 'FW3 Data/FW3 Compress/AST Bench/research1075')
)
$ErrorActionPreference='Stop'
$Results=Join-Path $PSScriptRoot 'results'
$Known=@{
    1929='D171D1A3AF74841D64D96E9A8188D6B4EA137D2968DAA26C2BCC0519C3C1ACD9'
    1951='9A1058A947CA533935CE2630F2AA5C1C8C122857CD74C8B26DAD53A042779C57'
    1957='0D8FCEC838AE83A0238F46405DD1182CCD601F902AB9039A6E092215A1E8E2C4'
}
$Engines=@{
    1951=1929,1951
    1952=1929
    1953=1929,1951
    1954=1951
    1955=1929,1951
    1956=1929,1951
    1957=1951,1957
    1958=1929,1951,1957
    1959=1929,1957
    1960=1957
    1961=1929
    1962=1957
    1963=1957
}
foreach($Id in $Engines.Keys | Sort-Object){
    $Folder=Join-Path $Archive $Id
    $Files=@("$Id.csv")
    if($Id -eq 1956){$Files+='hold1949.csv'}
    if($Id -eq 1960){$Files+='hold1960.csv'}
    foreach($File in $Files){
        if((Get-FileHash "$Folder/$File").Hash -ne (Get-FileHash "$Results/$File").Hash){throw "Mismatch $File"}
    }
    foreach($Engine in $Engines[$Id]){
        if((Get-FileHash "$Folder/duo$Engine.dll").Hash -ne $Known[$Engine]){throw "Engine $Engine / $Id"}
    }
    Write-Output "$Id archived"
}
py -B "$PSScriptRoot/literal-frame.py" $Results
if($LASTEXITCODE){throw 'Frame or reference mismatch'}
py -B "$PSScriptRoot/joint-batch.py" "$Results/1953.csv"
if($LASTEXITCODE){throw 'Paired test failed'}
py -B "$PSScriptRoot/match-mix.py" "$Results/1958.csv"
if($LASTEXITCODE){throw 'Invalid policy batch'}
py -B "$PSScriptRoot/literal-policies.py" $Results
if($LASTEXITCODE){throw 'Invalid fresh panel'}
Write-Output 'Verified 1951 through 1963'
