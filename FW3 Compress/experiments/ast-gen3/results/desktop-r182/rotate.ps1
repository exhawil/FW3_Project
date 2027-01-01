param([int]$Id,[int]$N=1,[string]$Arms='169,181',[string]$Sets='02-medium,04-random')
$ErrorActionPreference='Stop'
Set-Location $PSScriptRoot
$bin=(Get-Item .).FullName
if($bin -ne "$env:USERPROFILE\Documents\FW3 Data\FW3 Transfer\Received\Gen3D$Id" -or (Get-Item .).LinkType){throw 'scope'}
$result=New-Item -ItemType Directory "ResultsGen3D$Id"
$work=New-Item -ItemType Directory 'out'
if($work.Parent.FullName -ne $bin -or $work.LinkType){throw 'workspace'}
$report="$result\trace.csv"
'panel,round,arm,extract,open4k,one,sixteen,head,all,warm,other_open,other_read,other_close,reopen32'|Set-Content $report -Encoding ascii
$armsList=@($Arms.Split(','))
$order=0
foreach($set in $Sets.Split(',')){
    $inputDir=(Get-Item -LiteralPath "..\AST948Bench1231\Baseline\$set").FullName
    $archive="$work\$set.ast"
    & "$bin\fw3.exe" compress $inputDir --output $archive --threads 20
    if($LASTEXITCODE){throw 'compress'}
    $hash=(Get-FileHash $archive).Hash
    "$set $hash"|Add-Content "$result\archives.txt" -Encoding ascii
    foreach($k in 1..$N){
        $list=$armsList.Clone()
        if($list.Count -ne 3 -or $N -ne 3){throw "three arms, three rounds"}
        if($order%2){[array]::Reverse($list)}
        $j=($order+$k-1)%3
        $list=@($list[$j],$list[(1+$j)%3],$list[(2+$j)%3])
        foreach($arm in $list){

            $output=Join-Path $work.FullName "verify$set-$k-$arm"
            if(Test-Path -LiteralPath $output){throw 'existing path'}

            $exe=if($arm -eq "169"){"$bin\ref.exe"}elseif($arm -eq "181"){"$bin\trial.exe"}else{"$bin\r$arm.exe"}
            $trace=& "$bin\rotate.exe" $exe $archive $output $set
            if($LASTEXITCODE -or @($trace).Count -ne 1){throw "read trial $LASTEXITCODE"}
            & "$bin\compare.exe" $inputDir "$output\$set"
            if($LASTEXITCODE){throw "restore $LASTEXITCODE"}
            $row="$set,$k,$arm,$trace"
            $row|Add-Content -Encoding ascii $report
            $row
            $folder=Get-Item -LiteralPath $output
            if($folder.FullName -ne $output -or $folder.Parent.FullName -ne $work.FullName -or $folder.LinkType){throw 'unexpected entry'}
            $items=Get-ChildItem -LiteralPath $folder.FullName -Recurse -Force
            foreach($f in $items){
                if($f.LinkType -or !$f.FullName.StartsWith($output+'\')){throw 'unexpected link'}
            }
            $data=@($items |Where-Object {!$_.PSIsContainer})
            if($data.Count -ne 1000){throw 'count'}
            foreach($item in $data){[IO.File]::Delete($item.FullName)}
        }
    }
    if($hash -ne (Get-FileHash $archive).Hash){throw 'archive changed'}
    $f=Get-Item -LiteralPath $archive
    if($f.DirectoryName -ne $work.FullName -or $f.LinkType){throw 'path'}
    Remove-Item -LiteralPath $f.FullName
    ++$order
}
'PASS'
