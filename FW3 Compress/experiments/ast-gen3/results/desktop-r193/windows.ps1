param([int]$Id,[int]$N=1,[string]$Arms="192,198",[string]$Sets="01-easy,02-medium,03-hard,04-random")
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
    if($files.Count -ne 118){throw 'count'}
    foreach($item in $files){[IO.File]::Delete($item.FullName)}
}
function Remove-Archive([string]$FilePath){
    $f=Get-Item -LiteralPath $FilePath
    if($f.DirectoryName -ne $work.FullName -or $f.LinkType -or $f.Extension -ne '.ast'){throw 'path'}
    Remove-Item -LiteralPath $f.FullName
}
$inputFiles=@(Get-ChildItem "$env:windir\System32","$env:windir\SysWOW64","$env:windir\Microsoft.NET\Framework64\v4.0.30319" -File -Filter '*.dll'|Where-Object {
    $_.Name -match '^(system\.|mscor|windows\.|microsoft\.|d3d|d2d|dx|shell|mshtml|ieframe|direct|twinui|explorer|edge|wmp|win32|combase|core|text|user32|kernel|ntdll|mf|vcruntime)' -and !$_.LinkType -and $_.Length -gt 128KB
}|Sort-Object FullName|Select-Object -First 118)
if($inputFiles.Count -ne 118){throw 'source'}
$inputDir=(New-Item -ItemType Directory "$work\windows").FullName
foreach($i in 0..117){
    $file=$inputFiles[$i]
    Copy-Item -LiteralPath $file.FullName -Destination ("$inputDir\"+$i.ToString('D3')+'.bin')
}
"count=118 bytes=$(($inputFiles|Measure-Object Length -Sum).Sum)"|Set-Content "$result\windows.txt" -Encoding ascii
$order=0
foreach($set in 'windows'){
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
        $exe=if($arm -eq 192){"$bin\ref.exe"}else{"$bin\trial.exe"}
        $dir="$work\verify$set-$arm-$k"
        if(Test-Path -LiteralPath $dir){throw 'existing path'}
        $a="$work\first.ast"
        $b="$work\repeat.ast"
        $extract=Invoke-CLI $release ('extract "'+$archive+'" --output "'+$dir+'" --threads 20 --on-conflict fail')
        $first=Invoke-CLI $exe ('compress "'+$dir+'\'+$set+'" --output "'+$a+'" --threads 20')
        $repeat=Invoke-CLI $exe ('compress "'+$dir+'\'+$set+'" --output "'+$b+'" --threads 20')
        & "$bin\windows.exe" $inputDir "$dir\$set"
        if($LASTEXITCODE){throw 'restored content'}
        foreach($path in $a,$b){
            if((Get-FileHash $path).Hash -ne $hash){throw 'hash mismatch'}
            & "$env:windir\system32\fc.exe" /b $archive $path|Out-Null
            if($LASTEXITCODE){throw 'mismatch'}
            Remove-Archive $path
        }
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
