param([string]$Archive=(Join-Path ([Environment]::GetFolderPath('MyDocuments')) 'FW3 Data/FW3 Compress/AST Bench/research1075/gap1986'))
$ErrorActionPreference='Stop'
$known=@{
    1981='0077EC717B45158EC86F24798524648563C214A50989F8F62BC7AB7BD0023783'
    1987='9D32A7A797B093B8AFD52B959690A2B4F3556F04EFAF66F15A2B3D12436665CF'
    1989='C71A5905941684BAA57150A1F47B1EA657E593DCDA70398EB3240552F2AE5AE4'
    1996='11751CC52C41F97C38F12D0757DFDED98115271BBC62B6FBB9AE88EEEB84CF8B'
}
foreach($id in $known.Keys){
    if((Get-FileHash "$Archive/duo$id.dll").Hash -ne $known[$id]){throw "DLL $id"}
}
foreach($f in Import-Csv "$Archive/snapshot.csv"){
    if((Get-FileHash "$Archive/$($f.Name)").Hash -ne $f.Hash){throw $f.Name}
}
foreach($id in @(1986..2019)+@('hold1991')){
    if((Get-FileHash "$Archive/$id.csv").Hash -ne (Get-FileHash "$PSScriptRoot/results/$id.csv").Hash){throw "ledger $id"}
}
$desktop=@{
    'one.csv'='933049e0bf22d0f32735fab900b7be14a8e8c8fe59866e490cdfb4bd87b198c6'
    'multi.csv'='851ebabb36c2b36d940d0f7dc504c59e27b38f2c063991f48d85e89ca6e0ff29'
    'idle.txt'='c7dc81598666b0ebc1ebc1c2c9c42d3c8d9370003d09fb237b3bbc7c9786c724'
}
foreach($file in $desktop.Keys){
    if((Get-FileHash "$PSScriptRoot/results/2020/$file").Hash -ne $desktop[$file]){throw $file}
}
if((Get-FileHash "$Archive/fw.dll").Hash -ne 'F492D33628D6DB5E700EC61B4085377CE49FFDDD6FB66AFABDA5BD40F6FD2786'){throw 'adapter'}
if((Get-FileHash "$Archive/lzbench.exe").Hash -ne '20eebb21b2bc03bfa84a91fde4170cb5bb38d0e7b10bde0a402592b2527f58cf'){throw 'bench'}
foreach($id in @(1987..1992)+@(1996..1998)+@(2000..2018)){
    $script=if($id -ge 2000 -and $id -le 2008){'gap-workers'}else{'gap-batch'}
    py -B "$PSScriptRoot/$script.py" $id
    if($LASTEXITCODE){throw "check $id"}
}
py -B "$PSScriptRoot/gap-trace.py" "$PSScriptRoot/results" 1989 1990
if($LASTEXITCODE){throw 'trace'}
py -B "$PSScriptRoot/gap-proof.py" "$PSScriptRoot/results"
if($LASTEXITCODE){throw 'proof'}
'Checked 1986-2020'
