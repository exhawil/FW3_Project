param([string]$Result,[int]$Runs=6)
$ErrorActionPreference='Stop'
$report="$Result\disk.csv"
'panel,round,arm,ms,peak'|Set-Content -Encoding ascii $report
$bin=Get-Location
$work=New-Item -ItemType Directory 'disk'
foreach($set in '02-medium','01-easy','03-hard','04-random'){
    $inputDir=(Get-Item -LiteralPath "..\AST948Bench1231\Baseline\$set").FullName
    $archive="$($work.FullName)\$set.ast"
    & "$bin\test134.exe" compress $inputDir --output $archive --threads 20
    if($LASTEXITCODE){throw 'compress'}
    foreach($k in -1..($Runs-1)){
        foreach($i in 0..2){
            $arm=@(134,138,139)[(($i+3+$k)%3)]
            $p=[Diagnostics.Process]::new()
            $p.StartInfo.FileName="$bin\test$arm.exe"
            $p.StartInfo.Arguments='test "'+$archive+'" --threads 20'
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
            "$set,$k,$arm,$ms,$peak"|Add-Content -Encoding ascii $report
        }
    }
    $f=Get-Item -LiteralPath $archive
    if($f.DirectoryName -ne $work.FullName -or $f.LinkType){throw 'path'}
    Remove-Item -LiteralPath $f.FullName
}
'PASS'
