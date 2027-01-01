param([int]$Id,[int]$N=1,[string]$Arms='170,171,172,173',[string]$Sets='02-medium,04-random')
$ErrorActionPreference='Stop'
Set-Location $PSScriptRoot
$bin=(Get-Item .).FullName
if($bin -ne "$env:USERPROFILE\Documents\FW3 Data\FW3 Transfer\Received\Gen3D$Id" -or (Get-Item .).LinkType){throw 'scope'}
$result=New-Item -ItemType Directory "ResultsGen3D$Id"
$work=New-Item -ItemType Directory 'out'
if($work.Parent.FullName -ne $bin -or $work.LinkType){throw 'workspace'}
$report="$result\trace.csv"
'panel,round,ms,peak,arm,banks,jobs,blocked,wait,maxwait,first,read,run,join,writer,late,last,total'|Set-Content $report -Encoding ascii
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
        if(($order+$k)%2 -eq 0){[array]::Reverse($list)}
        foreach($arm in $list){
            $env:AST_TRIAL=$arm
            $output=Join-Path $work.FullName "verify$set-$k-$arm"
            if(Test-Path -LiteralPath $output){throw 'existing path'}
            $p=[Diagnostics.Process]::new()
            $p.StartInfo.FileName="$bin\trial.exe"
            $p.StartInfo.Arguments='extract "'+$archive+'" --output "'+$output+'" --threads 20 --on-conflict fail'
            $p.StartInfo.UseShellExecute=$false
            $p.StartInfo.CreateNoWindow=$true
            $p.StartInfo.RedirectStandardOutput=$true
            $p.StartInfo.RedirectStandardError=$true
            $t=[Diagnostics.Stopwatch]::StartNew()
            if(!$p.Start()){throw 'start'}
            $err=$p.StandardError.ReadToEndAsync();$stdout=$p.StandardOutput.ReadToEndAsync();$peak=0
            while(!$p.WaitForExit(5)){
                $p.Refresh()
                try{$peak=[Math]::Max([long]$peak,$p.PeakWorkingSet64)}catch{}
            }
            $ms=$t.Elapsed.TotalMilliseconds
            if($p.ExitCode){throw $err.Result}
            $p.Dispose()
            $trace=Get-Content "$bin\trace.csv" -Raw
            if(!$trace.StartsWith("$arm,")){throw 'trace'}
            & "$bin\compare.exe" $inputDir "$output\$set"
            if($LASTEXITCODE){throw "restore $LASTEXITCODE"}
            $row="$set,$k,$ms,$peak,$trace"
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
