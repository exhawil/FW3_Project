param([string]$Archive=(Join-Path ([Environment]::GetFolderPath('MyDocuments')) 'FW3 Data/FW3 Compress/AST Bench/research1075'))
$ErrorActionPreference='Stop'
$Results="$PSScriptRoot/results"
$known=@{
    '1929'='D171D1A3AF74841D64D96E9A8188D6B4EA137D2968DAA26C2BCC0519C3C1ACD9'
    '1957'='0D8FCEC838AE83A0238F46405DD1182CCD601F902AB9039A6E092215A1E8E2C4'
    '1970'='D44E487AF8B16B807B7D6B2962944ECA748FE4CAB442D7698A53F61971B3CE71'
    '1981'='0077EC717B45158EC86F24798524648563C214A50989F8F62BC7AB7BD0023783'
}
foreach($id in 1964..1985){
    $folder="$Archive/$id"
    $list=@("$id.csv")
    if($id -eq 1973){$list+='hold1960.csv'}
    if($id -in 1980,1983){$list+="hold$id.csv"}
    foreach($f in $list){
        if((Get-FileHash "$folder/$f").Hash -ne (Get-FileHash "$Results/$f").Hash){throw "Changed $id $f"}
    }
    $engines=switch($id){
        1969 { @() }
        1970 {1929,1970}
        1971 {1929,1957,1970}
        1975 {1957,1970}
        1981 {1957,1981}
        1982 {1929,1957,1981}
        default {if($id -le 1972){1929}elseif($id -lt 1980){1970}else{1981}}
    }
    foreach($e in $engines){
        if((Get-FileHash "$folder/duo$e.dll").Hash -ne $known["$e"]){throw "Changed $id $e"}
    }
    if(!(Get-ChildItem $folder -Filter '*.exe')){throw "Missing driver $id"}
}
foreach($file in 'plan-grid','plan-race','plan-pilot','plan-check','island-check','island-frame-check'){
    py -B "$PSScriptRoot/$file.py" $Results
    if($LASTEXITCODE){throw $file}
}
foreach($id in 1971,1982){
    py -B "$PSScriptRoot/match-mix.py" "$Results/$id.csv"
    if($LASTEXITCODE){throw $id}
}
$edges=Import-Csv "$Results/1985.csv"
if($edges.Count -ne 2 -or ($edges.mode -join ',') -ne '13,18'){throw 'Incorrect edge IDs'}
foreach($r in $edges){
    if($r.frames -ne 96 -or $r.private -ne 96 -or $r.rejected -ne 864){throw 'Guard mismatch'}
}
'Checked 1964-1985'
