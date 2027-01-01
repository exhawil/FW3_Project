param([int]$Id,[int]$N=1,[string]$Arms="184,185,186,187",[string]$Sets="01-easy,02-medium,03-hard,04-random")
$ErrorActionPreference='Stop'
Set-Location $PSScriptRoot
$bin=(Get-Item .).FullName
if($bin -ne "$env:USERPROFILE\Documents\FW3 Data\FW3 Transfer\Received\Gen3D$Id" -or (Get-Item .).LinkType){throw 'scope'}
$result=New-Item -ItemType Directory "ResultsGen3D$Id"
$work=New-Item -ItemType Directory out
if($work.Parent.FullName -ne $bin -or $work.LinkType){throw 'work'}
$report="$result\trace.csv"
'panel,round,pass,ms,arm,opens,parallel,queued,prepare,open_small,open_large,read,gather,last,ahead,join,pack,engine,wait_input,wait_write'|Set-Content $report -Encoding ascii
function Invoke-CLI([string]$ExeFile,[string]$Arguments){
    $p=[Diagnostics.Process]::new()
    $p.StartInfo.FileName=$ExeFile
    $p.StartInfo.Arguments=$Arguments
    $p.StartInfo.UseShellExecute=$false
    $p.StartInfo.CreateNoWindow=$true
    $p.StartInfo.RedirectStandardError=$true
    $watch=[Diagnostics.Stopwatch]::StartNew()
    if(!$p.Start()){throw 'start'}
    $err=$p.StandardError.ReadToEndAsync()
    $p.WaitForExit()
    $ms=$watch.Elapsed.TotalMilliseconds
    if($p.ExitCode){throw $err.Result}
    $p.Dispose()
    $ms
}
function Remove-VerifiedData([string]$Folder){
    $f=Get-Item -LiteralPath $Folder
    if($f.FullName -ne $Folder -or $f.LinkType -or $f.Parent.FullName -ne $work.FullName){throw 'path'}
    $items=Get-ChildItem $Folder -Force -Recurse
    foreach($item in $items){
        if($item.LinkType -or !$item.FullName.StartsWith($Folder+'\')){throw 'link'}
    }
    $files=@($items|Where-Object {!$_.PSIsContainer})
    if($files.Count -ne 1000){throw 'count'}
    foreach($item in $files){[IO.File]::Delete($item.FullName)}
}
function Remove-Archive([string]$FilePath){
    $f=Get-Item -LiteralPath $FilePath
    if($f.DirectoryName -ne $work.FullName -or $f.LinkType -or $f.Extension -ne '.ast'){throw 'path'}
    Remove-Item -LiteralPath $f.FullName
}
$order=0
foreach($set in $Sets.Split(',')){
    $inputDir=(Get-Item -LiteralPath "..\AST948Bench1231\Baseline\$set").FullName
    $archive="$work\$set.ast"
    $release="$bin\fw3.exe"
    $null=Invoke-CLI $release ('compress "'+$inputDir+'" --output "'+$archive+'" --threads 20')
    $hash=(Get-FileHash $archive).Hash
    "$set $hash"|Add-Content "$result\archives.txt" -Encoding ascii
    $list=$Arms.Split(',')
    foreach($k in 1..$N){
      $line=$list.Clone()
      if(($order+$k)%2 -eq 0){[array]::Reverse($line)}
      foreach($j in 0..($line.Count-1)){
        $arm=$line[($j+[int][Math]::Floor($order/2))%$line.Count]
        $env:AST_TRIAL=$arm
        $exe="$bin\trial.exe"
        $dir="$work\verify$set-$arm-$k"
        if(Test-Path -LiteralPath $dir){throw 'existing path'}
        $a="$work\first.ast"
        $b="$work\repeat.ast"
        $extract=Invoke-CLI $release ('extract "'+$archive+'" --output "'+$dir+'" --threads 20 --on-conflict fail')
        $first=Invoke-CLI $exe ('compress "'+$dir+'\'+$set+'" --output "'+$a+'" --threads 20')
        $trace=(Get-Content times.csv -Raw)+','+(Get-Content engine.csv -Raw)
        $repeat=Invoke-CLI $exe ('compress "'+$dir+'\'+$set+'" --output "'+$b+'" --threads 20')
        $trace2=(Get-Content times.csv -Raw)+','+(Get-Content engine.csv -Raw)
        if(!$trace.StartsWith("$arm,1000,") -or !$trace2.StartsWith("$arm,1000,")){throw 'trace'}
        & "$bin\compare.exe" $inputDir "$dir\$set"
        if($LASTEXITCODE){throw 'restored content'}
        foreach($path in $a,$b){
            if((Get-FileHash $path).Hash -ne $hash){throw 'hash mismatch'}
            & "$env:windir\system32\fc.exe" /b $archive $path|Out-Null
            if($LASTEXITCODE){throw 'mismatch'}
            Remove-Archive $path
        }
        "$set,$k,fresh,$first,$trace"|Add-Content $report -Encoding ascii
        "$set,$k,repeat,$repeat,$trace2"|Add-Content $report -Encoding ascii
        "$set $arm $first $repeat $trace"
        Remove-VerifiedData $dir
      }
    }
    if($hash -ne (Get-FileHash $archive).Hash){throw 'changed'}
    Remove-Archive $archive
    ++$order
}
'PASS'
