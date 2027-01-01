param([string]$Result,[int]$Runs=4)
$ErrorActionPreference='Stop'
$report="$Result\disk.csv"
'panel,round,arm,ms,peak'|Set-Content -Encoding ascii $report
$bin=(Get-Location).Path
$work=New-Item -ItemType Directory 'out'
if($work.Parent.FullName -ne $bin -or $work.LinkType){throw 'workspace'}
foreach($set in '02-medium','04-random','01-easy','03-hard'){
    $inputDir=(Get-Item -LiteralPath "..\AST948Bench1231\Baseline\$set").FullName
    $archive="$($work.FullName)\$set.ast"
    & "$bin\test134.exe" compress $inputDir --output $archive --threads 20
    if($LASTEXITCODE){throw 'compress'}
    foreach($k in 1..$Runs){
        foreach($i in 0,1){
            $arm=@(134,139)[($i+$k)%2]
            $output=Join-Path $work.FullName "verify$set-$k-$arm"
            if(Test-Path -LiteralPath $output){throw 'existing path'}
            $p=[Diagnostics.Process]::new()
            $p.StartInfo.FileName="$bin\test$arm.exe"
            $p.StartInfo.Arguments='extract "'+$archive+'" --output "'+$output+'" --threads 20 --on-conflict fail'
            $p.StartInfo.UseShellExecute=$false
            $p.StartInfo.CreateNoWindow=$true
            $p.StartInfo.RedirectStandardOutput=$true
            $p.StartInfo.RedirectStandardError=$true
            $t=[Diagnostics.Stopwatch]::StartNew()
            if(!$p.Start()){throw 'start'}
            $peak=0
            while(!$p.WaitForExit(5)){
                $p.Refresh()
                try{$peak=[Math]::Max([long]$peak,$p.PeakWorkingSet64)}catch{}
            }
            $ms=$t.Elapsed.TotalMilliseconds
            if($p.ExitCode){throw $p.StandardError.ReadToEnd()}
            $p.Dispose()
            & "$bin\match.exe" $inputDir "$output\$set"
            if($LASTEXITCODE){throw "restore $LASTEXITCODE"}
            "$set,$k,$arm,$ms,$peak"|Add-Content -Encoding ascii $report
            $folder=Get-Item -LiteralPath $output
            if($folder.FullName -ne $output -or $folder.Parent.FullName -ne $work.FullName -or $folder.LinkType){throw 'unexpected entry'}
            $items=Get-ChildItem -LiteralPath $folder.FullName -Recurse -Force
            foreach($f in $items){
                if($f.LinkType -or !$f.FullName.StartsWith($output+'\')){throw 'unexpected link'}
            }
            $data=@($items |Where-Object {!$_.PSIsContainer})
            if($data.Count -ne 1000){throw 'count'}
            Remove-Item -LiteralPath $data.FullName
        }
    }
    $f=Get-Item -LiteralPath $archive
    if($f.DirectoryName -ne $work.FullName -or $f.LinkType){throw 'path'}
    Remove-Item -LiteralPath $f.FullName
}
'PASS'
