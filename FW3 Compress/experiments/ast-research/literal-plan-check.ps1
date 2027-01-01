param(
    [string]$Archive = (Join-Path ([Environment]::GetFolderPath('MyDocuments')) 'FW3 Data/FW3 Compress/AST Bench/research1075')
)
$ErrorActionPreference='Stop'
$Results=Join-Path $PSScriptRoot 'results'
foreach($Id in 1946..1950){
    $Folder=Join-Path $Archive $Id
    $Files=@("$Id.csv")
    if($Id -eq 1949){$Files+='hold1949.csv'}
    foreach($File in $Files){
        if((Get-FileHash "$Folder/$File").Hash -ne (Get-FileHash "$Results/$File").Hash){throw "Mismatch $File"}
    }
    if((Get-FileHash "$Folder/duo1929.dll").Hash -ne 'D171D1A3AF74841D64D96E9A8188D6B4EA137D2968DAA26C2BCC0519C3C1ACD9'){throw "Engine $Id"}
}
py -B "$PSScriptRoot/literal-split.py" $Results
if($LASTEXITCODE){throw 'Split experiment failed'}
foreach($Id in 1947..1949){
    py -B "$PSScriptRoot/literal-writer.py" $Results $Id
    if($LASTEXITCODE){throw "Invalid writer data $Id"}
}
$Cases=(Import-Csv "$Results/1948.csv" | Where-Object trial -eq 0 | Measure-Object -Sum -Property mixed).Sum * 2
$Edges=@(Import-Csv "$Results/1950.csv")
if($Edges.Count -ne 1 -or $Cases -le 0 -or [int]$Edges[0].valid -ne $Cases -or
    [int]$Edges[0].truncated -ne 6*$Cases -or [int]$Edges[0].overlap -le 0 -or
    [int]$Edges[0].damaged -ne 5*$Cases+[int]$Edges[0].overlap){throw 'Invalid mixed edge test'}
Write-Output "Verified 1946 through 1950 including $Cases protected mixed reads"
