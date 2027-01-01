param([int]$Id)
$ErrorActionPreference='Stop'
Set-Location $PSScriptRoot
$bin=(Get-Item .).FullName
if($bin -ne "$env:USERPROFILE\Documents\FW3 Data\FW3 Transfer\Received\Gen3D$Id" -or (Get-Item .).LinkType){throw 'scope'}
$result=New-Item -ItemType Directory "ResultsGen3D$Id"
$work=New-Item -ItemType Directory out
if($work.Parent.FullName -ne $bin -or $work.LinkType){throw 'work'}
$report="$result\trace.csv"
'panel,round,arm,extract,firstpack,repeatpack,identical'|Set-Content $report -Encoding ascii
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
foreach($set in '03-hard','01-easy','04-random','02-medium'){
    $inputDir=(Get-Item -LiteralPath "..\AST948Bench1231\Baseline\$set").FullName
    $archive="$work\$set.ast"
    $release="$bin\fw3.exe"
    $null=Invoke-CLI $release ('compress "'+$inputDir+'" --output "'+$archive+'" --threads 20')
    $hash=(Get-FileHash $archive).Hash
    "$set $hash"|Add-Content "$result\archives.txt" -Encoding ascii
    $list=@(169,181,183)
    if($order%2){[array]::Reverse($list)}
    foreach($j in 0..2){
        $arm=$list[($j+$order)%3]
        $exe=if($arm -eq 169){"$bin\ref.exe"}elseif($arm -eq 181){"$bin\trial.exe"}else{"$bin\r183.exe"}
        $dir="$work\verify$set-$arm"
        if(Test-Path -LiteralPath $dir){throw 'existing path'}
        $a="$work\first.ast"
        $b="$work\repeat.ast"
        $extract=Invoke-CLI $exe ('extract "'+$archive+'" --output "'+$dir+'" --threads 20 --on-conflict fail')
        $first=Invoke-CLI $release ('compress "'+$dir+'\'+$set+'" --output "'+$a+'" --threads 20')
        $repeat=Invoke-CLI $release ('compress "'+$dir+'\'+$set+'" --output "'+$b+'" --threads 20')
        & "$bin\compare.exe" $inputDir "$dir\$set"
        if($LASTEXITCODE){throw 'restored content'}
        $identical=0
        foreach($path in $a,$b){
            if((Get-FileHash $path).Hash -eq $hash){
                & "$env:windir\system32\fc.exe" /b $archive $path|Out-Null
                if($LASTEXITCODE){throw 'different despite hash'}
                ++$identical
            }else{
                $dest="$work\check$set-$arm-"+[IO.Path]::GetFileNameWithoutExtension($path)
                $null=Invoke-CLI $release ('extract "'+$path+'" --output "'+$dest+'" --threads 20 --on-conflict fail')
                & "$bin\compare.exe" $inputDir "$dest\$set"
                if($LASTEXITCODE){throw 'repacked content'}
                Remove-VerifiedData $dest
            }
            Remove-Archive $path
        }
        $row="$set,1,$arm,$extract,$first,$repeat,$identical"
        $row|Add-Content $report -Encoding ascii
        $row
        Remove-VerifiedData $dir
    }
    if($hash -ne (Get-FileHash $archive).Hash){throw 'changed'}
    Remove-Archive $archive
    ++$order
}
'PASS'
