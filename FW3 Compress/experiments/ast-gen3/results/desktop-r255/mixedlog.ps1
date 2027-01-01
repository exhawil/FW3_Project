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
    if($files.Count -ne $seq.Count){throw 'count'}
    foreach($item in $files){[IO.File]::Delete($item.FullName)}
}
function Remove-Archive([string]$FilePath){
    $f=Get-Item -LiteralPath $FilePath
    if($f.DirectoryName -ne $work.FullName -or $f.LinkType -or $f.Extension -ne '.ast'){throw 'path'}
    Remove-Item -LiteralPath $f.FullName
}
$pool=@(Get-ChildItem "$env:windir\System32","$env:windir\SysWOW64" -File -Filter '*.dll'|Where-Object {
    !($_.Attributes -band [IO.FileAttributes]::ReparsePoint) -and $_.Length -ge 4MB -and $_.Length -le 40MB
}|Sort-Object FullName)
$source=New-Item -ItemType Directory "$work\original"
$out=[IO.File]::Open("$source\aggregate.bin",'CreateNew','Write','None')
try{
    foreach($f in $pool){
        $inFile=[IO.File]::OpenRead($f.FullName)
        try{$inFile.CopyTo($out)}finally{$inFile.Dispose()}
        if($out.Position -ge 320MB){break}
    }
}finally{$out.Dispose()}
$release="$bin\fw3.exe"
$null=Invoke-CLI $release ('compress "'+$source+'\aggregate.bin" --output "'+$work+'\outer.zip" --threads 20')
$null=Invoke-CLI $release ('compress "'+$source+'\aggregate.bin" --output "'+$work+'\inner.ast" --threads 20')
$files=@("$work\outer.zip","$work\inner.ast","$source\aggregate.bin")
$sizes=@(foreach($path in $files){(Get-Item -LiteralPath $path).Length})
if($sizes[0] -lt 80MB -or $sizes[0]+$sizes[1] -lt 128MB -or $sizes[2] -lt 320MB){throw 'corpus'}
$sizes -join ','|Set-Content "$result\layout.txt" -Encoding ascii
$env:AST_METERS="$result\meters.csv"
$order=0
foreach($set in 'wrapped','packed_first','raw_first'){
    $inputDir=(New-Item -ItemType Directory "$work\$set").FullName
    $seq=if($set -eq 'wrapped'){@(0,1)}elseif($set -eq 'packed_first'){@(0,1,2)}else{@(2,0,1)}
    foreach($i in 0..($seq.Count-1)){Copy-Item -LiteralPath $files[$seq[$i]] -Destination "$inputDir\$i.bin"}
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
        $arm=$line[($j+$(if(($order+$k)%2 -eq 0){-$order}else{$order}))%$line.Count]
        $env:AST_TRIAL=$arm
        $exe=if($arm -eq 254){"$bin\ref.exe"}elseif($arm -ge 255){"$bin\trial.exe"}else{throw "arm"}
        $dir="$work\verify$set-$arm-$k"
        if(Test-Path -LiteralPath $dir){throw 'existing path'}
        $a="$work\first.ast"
        $b="$work\repeat.ast"
        $extract=Invoke-CLI $release ('extract "'+$archive+'" --output "'+$dir+'" --threads 20 --on-conflict fail')
        $env:AST_CASE="$set,$k,$arm,fresh"
        $first=Invoke-CLI $exe ('compress "'+$dir+'\'+$set+'" --output "'+$a+'" --threads 20')
        $env:AST_CASE="$set,$k,$arm,repeat"
        $repeat=Invoke-CLI $exe ('compress "'+$dir+'\'+$set+'" --output "'+$b+'" --threads 20')
        foreach($f in Get-ChildItem -LiteralPath $inputDir -File){
            $copy=Get-Item -LiteralPath "$dir\$set\$($f.Name)"
            if($f.Length -ne $copy.Length -or $f.LastWriteTimeUtc.Ticks -ne $copy.LastWriteTimeUtc.Ticks){throw 'metadata'}
            & "$env:windir\system32\fc.exe" /b $f.FullName $copy.FullName |Out-Null
            if($LASTEXITCODE){throw 'content'}
        }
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
