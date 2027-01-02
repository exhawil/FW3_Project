$ErrorActionPreference='Stop'
$homePath=(Get-Item .).FullName
if($homePath -ne "$env:USERPROFILE\Documents\FW3 Data\FW3 Transfer\Received\Zip916" -or (Get-Item .).LinkType){throw 'path'}
$base=(Get-Item '..\AST948Bench1231\Baseline').FullName
if((Get-PSDrive C).Free -lt 4GB){throw 'space'}
$work=(New-Item -ItemType Directory trial).FullName
'threads,panel,arm,ms,bytes'|Set-Content runs.csv -Encoding ascii
Get-CimInstance Win32_Processor|Select-Object Name,LoadPercentage
$i=0
foreach($threads in 20,1){foreach($panel in '02-medium','03-hard','01-easy','04-random'){
 $dir="$base\$panel";$a="$work\bench.zip";$out="$work\unpack"
 foreach($file in (Get-ChildItem $dir -File -Recurse)){$s=$file.OpenRead();try{$s.CopyTo([IO.Stream]::Null)}finally{$s.Dispose()}}

 $arms=if($i%2){'short916','base'}else{'base','short916'}
 foreach($arm in $arms){
    if(Test-Path $out){throw 'occupied'}
    $s=[Diagnostics.Stopwatch]::StartNew()
    & ".\$arm.exe" compress $dir --output $a --threads $threads|Out-Null
    $ms=$s.Elapsed.TotalMilliseconds
    if($LASTEXITCODE){throw 'pack'}
    $len=(Get-Item $a).Length
    & .\base.exe test $a --threads 20|Out-Null
    if($LASTEXITCODE){throw 'bad'}
    "$threads,$panel,$arm,$ms,$len"|Tee-Object -FilePath runs.log -Append
    $f=Get-Item -LiteralPath $a
    if($f.DirectoryName -ne $work -or $f.LinkType -or $f.Name -ne 'bench.zip'){throw 'archive'}
    Remove-Item -LiteralPath $f.FullName
 }
 ++$i
}
} 'PASS'
