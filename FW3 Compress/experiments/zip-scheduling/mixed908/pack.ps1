$ErrorActionPreference='Stop'
$homePath=(Get-Item .).FullName
if($homePath -ne "$env:USERPROFILE\Documents\FW3 Data\FW3 Transfer\Received\Zip909" -or (Get-Item .).LinkType){throw 'path'}
$base=(Get-Item '..\AST948Bench1231\Baseline').FullName
if((Get-PSDrive C).Free -lt 4GB){throw 'space'}
$work=(New-Item -ItemType Directory trial).FullName
'panel,arm,ms,bytes'|Set-Content runs.csv -Encoding ascii
Get-CimInstance Win32_Processor|Select-Object Name,LoadPercentage
$i=0
foreach($panel in '02-medium','03-hard','01-easy','04-random'){
 $dir="$base\$panel";$a="$work\bench.zip";$out="$work\unpack"
 foreach($file in (Get-ChildItem $dir -File -Recurse)){$s=$file.OpenRead();try{$s.CopyTo([IO.Stream]::Null)}finally{$s.Dispose()}}

 $arms=if($i%2){'new','base'}else{'base','new'}
 foreach($arm in $arms){
    if(Test-Path $out){throw 'occupied'}
    $s=[Diagnostics.Stopwatch]::StartNew()
    & ".\$arm.exe" compress $dir --output $a --threads 20|Out-Null
    $ms=$s.Elapsed.TotalMilliseconds
    if($LASTEXITCODE){throw 'pack'}
    $len=(Get-Item $a).Length
    & .\new.exe extract $a --output $out --threads 20|Out-Null
    if($LASTEXITCODE){throw "restore"}
    & .\compare.exe $dir "$out\$panel"
    if($LASTEXITCODE){throw "compare $LASTEXITCODE"}
    "$panel,$arm,$ms,$len"|Tee-Object -FilePath runs.log -Append
    "$panel,$arm,$ms,$len"|Add-Content runs.csv -Encoding ascii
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
 if($f.DirectoryName -ne $work -or $f.LinkType -or $f.Name -ne 'bench.zip'){throw 'archive'}
 Remove-Item -LiteralPath $f.FullName
 }
 ++$i
}
'PASS'
