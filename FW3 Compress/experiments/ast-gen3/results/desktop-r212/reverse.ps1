param([int]$Id,[int]$N=1,[string]$Arms="192,199",[string]$Sets="01-easy,02-medium,03-hard,04-random")
$ErrorActionPreference='Stop'
Set-Location $PSScriptRoot
$bin=(Get-Item .).FullName
if($bin -ne "$env:USERPROFILE\Documents\FW3 Data\FW3 Transfer\Received\Gen3D$Id" -or (Get-Item .).LinkType){throw 'scope'}
$result=New-Item -ItemType Directory "ResultsGen3D$Id"
$work=New-Item -ItemType Directory out
if($work.Parent.FullName -ne $bin -or $work.LinkType){throw 'work'}
$report="$result\trace.csv"
'panel,round,pass,arm,ms,peak,handles,cpu'|Set-Content $report -Encoding ascii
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
    [long]$peak=0
    [int]$handles=0
    [double]$cpu=0
    while(!$p.WaitForExit(5)){
        $p.Refresh()
        try{
            $peak=[Math]::Max($peak,$p.PeakWorkingSet64)
            $handles=[Math]::Max($handles,$p.HandleCount)
            $cpu=$p.TotalProcessorTime.TotalMilliseconds
        }catch{}
    }
    $ms=$watch.Elapsed.TotalMilliseconds
    if($p.ExitCode){throw $err.Result}
    $cpu=$p.TotalProcessorTime.TotalMilliseconds
    $p.Dispose()
    "$ms,$peak,$handles,$cpu"
}
function Remove-VerifiedData([string]$Folder){
    $f=Get-Item -LiteralPath $Folder
    if($f.FullName -ne $Folder -or $f.LinkType -or $f.Parent.FullName -ne $work.FullName){throw 'path'}
    $items=Get-ChildItem $Folder -Force -Recurse
    foreach($item in $items){
        if($item.LinkType -or !$item.FullName.StartsWith($Folder+'\')){throw 'link'}
    }
    $files=@($items|Where-Object {!$_.PSIsContainer})
    if($files.Count -ne 512){throw 'count'}
    foreach($item in $files){[IO.File]::Delete($item.FullName)}
}
function Remove-Archive([string]$FilePath){
    $f=Get-Item -LiteralPath $FilePath
    if($f.DirectoryName -ne $work.FullName -or $f.LinkType -or $f.Extension -ne '.ast'){throw 'path'}
    Remove-Item -LiteralPath $f.FullName
}
$pool=@(Get-ChildItem "$env:windir\System32","$env:windir\SysWOW64" -File -Filter '*.dll'|Where-Object {
    !($_.Attributes -band [IO.FileAttributes]::ReparsePoint)
}|Sort-Object FullName)
$big=@()
$total=0L
foreach($f in ($pool|Where-Object {$_.Length -ge 2MB -and $_.Length -le 40MB}|Sort-Object Length -Descending)){
    if($total+$f.Length -gt 168MB){continue}
    $big+=$f
    $total+=$f.Length
    if($total -ge 161MB){break}
}
if($total -lt 161MB){throw 'need more large libraries'}
$small=@($pool|Where-Object {$_.Length -ge 4KB -and $_.Length -le 40KB}|Select-Object -First (512-$big.Count))
$parts=$big+$small
if($parts.Count -ne 512){throw 'need more small libraries'}
$bytes=($parts|Measure-Object Length -Sum).Sum
if($bytes -lt 160MB -or $bytes -gt 192MB){throw 'size'}
"total=$bytes big=$($big.Count) big_bytes=$total small=$($small.Count)"|Set-Content "$result\layout.txt" -Encoding ascii
$order=0
foreach($set in 'prefix','suffix'){
    $inputDir=(New-Item -ItemType Directory "$work\$set").FullName
    if($set -eq 'prefix'){$parts=$small+$big}else{$parts=$big+$small}
    foreach($i in 0..511){Copy-Item -LiteralPath $parts[$i].FullName -Destination ("$inputDir\"+$i.ToString('D4')+'.bin')}
    $p=[Diagnostics.Process]::new()
    $p.StartInfo.FileName="$bin\proof.exe"
    $p.StartInfo.Arguments='compress "'+$inputDir+'" --output "'+$work+'\check'+$set+'.ast" --threads 20'
    $p.StartInfo.UseShellExecute=$false
    $p.StartInfo.CreateNoWindow=$true
    $p.StartInfo.RedirectStandardError=$true
    if(!$p.Start() -or !$p.WaitForExit(30000)){throw 'proof'}
    $msg=$p.StandardError.ReadToEnd().Trim()
    if($p.ExitCode -or (($msg -match '^suffix=') -ne ($set -eq 'suffix'))){throw "path $msg"}
    $p.Dispose()
    "$set $msg".Trim()|Add-Content "$result\layout.txt" -Encoding ascii
    $archive="$work\$set.ast"
    $release="$bin\fw3.exe"
    $null=Invoke-CLI $release ('compress "'+$inputDir+'" --output "'+$archive+'" --threads 20')
    $hash=(Get-FileHash $archive).Hash
    & "$bin\equal.exe" $archive "$work\check$set.ast" $archive
    if($LASTEXITCODE){throw "proof equality"}
    "$set $hash"|Add-Content "$result\archives.txt" -Encoding ascii
    $list=$Arms.Split(',')
    foreach($k in 1..$N){
      $line=$list.Clone()
      if(($order+$k)%2 -eq 0){[array]::Reverse($line)}
      foreach($j in 0..($line.Count-1)){
        $arm=$line[($j+$(if(($order+$k)%2 -eq 0){-$order}else{$order}))%$line.Count]
        $env:AST_TRIAL=$arm
        $exe=if($arm -eq 210){"$bin\ref.exe"}elseif($arm -eq 219){"$bin\trial.exe"}else{throw "arm"}
        $dir="$work\verify$set-$arm-$k"
        if(Test-Path -LiteralPath $dir){throw 'existing path'}
        $a="$work\first.ast"
        $b="$work\repeat.ast"
        $extract=Invoke-CLI $release ('extract "'+$archive+'" --output "'+$dir+'" --threads 20 --on-conflict fail')
        $first=Invoke-CLI $exe ('compress "'+$dir+'\'+$set+'" --output "'+$a+'" --threads 20')
        $repeat=Invoke-CLI $exe ('compress "'+$dir+'\'+$set+'" --output "'+$b+'" --threads 20')
        & "$bin\files.exe" $inputDir "$dir\$set"
        if($LASTEXITCODE){throw 'restored content'}
        & "$bin\equal.exe" $archive $a $b
        if($LASTEXITCODE){throw 'archive mismatch'}
        Remove-Archive $a
        Remove-Archive $b
        "$set,$k,fresh,$arm,$first"|Add-Content $report -Encoding ascii
        "$set,$k,repeat,$arm,$repeat"|Add-Content $report -Encoding ascii
        "$set $arm $first $repeat"
        Remove-VerifiedData $dir
      }
    }
    if($hash -ne (Get-FileHash $archive).Hash){throw 'changed'}
    Remove-Archive $archive
    ++$order
}
'PASS'
