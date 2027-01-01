param([int]$Id)
$ErrorActionPreference='Stop'
Set-Location -LiteralPath $PSScriptRoot
$homePath=(Get-Item .).FullName
if($homePath -ne "$env:USERPROFILE\Documents\FW3 Data\FW3 Transfer\Received\Gen3D$Id" -or (Get-Item .).LinkType){throw 'scope'}
$base=(Get-Item '..\AST948Bench1231\Baseline').FullName
$r=(New-Item -ItemType Directory "ResultsGen3D$Id").FullName
$work=(New-Item -ItemType Directory 'trial').FullName
$second=(New-Item -ItemType Directory 'second').FullName
Copy-Item .\native2.exe,.\7z.dll -Destination $second
Copy-Item .\Gen2.dll "$second\FW3Ast.dll"
'panel,arm,mode,bytes,pack,unpack,src,encode,store,load,decode,dest,sha256'|Set-Content "$r/runs.csv" -Encoding ascii
function Invoke-Measure([string]$Exe,[string[]]$Options){
    $clock=[Diagnostics.Stopwatch]::StartNew()
    & "$homePath\$Exe" @Options |Out-Null
    $ms=$clock.Elapsed.TotalMilliseconds
    if($LASTEXITCODE){throw "$Exe failed $LASTEXITCODE"}
    $err=$null
    $times=',,'
    if($Exe -eq 'common.exe'){
        if((Get-Content -LiteralPath "$homePath/phase.txt" -Raw) -notmatch 'PHASE ([0-9.]+) ([0-9.]+) ([0-9.]+)'){throw 'no phase'}
        $times=$Matches[1]+','+$Matches[2]+','+$Matches[3]
    }
    return ('{0:F3},' -f $ms)+$times
}
function Invoke-Trial($panel,$arm,$mode){
    $dir=Join-Path $base $panel
    $env:AST_SERIAL=$null;$env:AST_NOAHEAD=$null
    if($mode -eq 'serial'){$env:AST_SERIAL='1'}
    if($mode -ne 'full'){$env:AST_NOAHEAD='1'}
    $exe=switch($arm){
        'app1'{'native1.exe'}
        'app2'{'second\native2.exe'}
        'app3'{if($mode -eq 'full' -and !$ab){'fw3.exe'}else{'toggle.exe'}}
        default{$env:AST_CODEC=$arm;'common.exe'}
    }
    $a="$work\bench.ast";$out="$work\unpack"
    if((Test-Path $a) -or (Test-Path $out)){throw 'occupied'}
    $p=Invoke-Measure $exe @('compress',$dir,'--output',$a,'--threads','20')
    $u=Invoke-Measure $exe @('extract',$a,'--output',$out,'--threads','20')
    & "$homePath\compare.exe" $dir "$out\$panel"
    if($LASTEXITCODE){throw "verify failed $LASTEXITCODE"}
    $len=(Get-Item $a).Length;$hash=(Get-FileHash $a).Hash
    $p1,$p2=$p.Split(',',2);$u1,$u2=$u.Split(',',2)
    if($exe -eq "toggle.exe"){$arm="toggle"}
    "$panel,$arm,$mode,$len,$p1,$u1,$p2,$u2,$hash"|Add-Content "$r/runs.csv" -Encoding ascii
    "$panel $arm $mode $p1 $u1"
    $root=Get-Item -LiteralPath $out
    if($root.LinkType -or $root.Parent.FullName -ne $work -or $root.Name -ne 'unpack'){throw 'folder'}
    $items=Get-ChildItem -LiteralPath $root.FullName -Recurse -Force
    foreach($f in $items){
        if($f.LinkType -or ($f.Attributes -band [IO.FileAttributes]::ReparsePoint) -or !$f.FullName.StartsWith($out+'\')){throw 'unsafe'}
    }
    $files=@($items|Where-Object {!$_.PSIsContainer})
    if($files.Count -ne 1000){throw 'count'}
    Remove-Item -LiteralPath $files.FullName
    foreach($f in ($items|Where-Object {$_.PSIsContainer}|Sort-Object {$_.FullName.Length} -Descending)){Remove-Item -LiteralPath $f.FullName}
    Remove-Item -LiteralPath $out
    $f=Get-Item -LiteralPath $a
    if($f.DirectoryName -ne $work -or $f.LinkType -or $f.Name -ne 'bench.ast'){throw 'archive'}
    Remove-Item -LiteralPath $f.FullName
}
$panels='02-medium','03-hard','01-easy','04-random'
$col=0
foreach($panel in $panels){
    $apps='app1','app2','app3'
    foreach($idx in 0..2){Invoke-Trial $panel $apps[(($idx+$col)%3)] 'full'}
    ++$col
}
$col=0
foreach($panel in $panels){
    $ab=$true; $order=if($col%2){'serial','parallel','full'}else{'full','parallel','serial'}
    foreach($m in $order){Invoke-Trial $panel app3 $m}
    ++$col
}
$col=0
foreach($panel in $panels){
    foreach($idx in 0..4){Invoke-Trial $panel (1+(($idx+$col)%5)) 'full'}
    ++$col
}
'PASS'|Set-Content "$r/status.txt" -Encoding ascii
