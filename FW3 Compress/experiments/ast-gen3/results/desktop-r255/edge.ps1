param([int]$Id)
$ErrorActionPreference='Stop'
$bin=(Get-Item .).FullName
if($bin -ne "$env:USERPROFILE\Documents\FW3 Data\FW3 Transfer\Received\Gen3D$Id" -or (Get-Item .).LinkType){throw 'scope'}
$result=Get-Item "ResultsGen3D$Id"
if($result.Parent.FullName -ne $bin -or $result.LinkType){throw 'result'}
$root=New-Item -ItemType Directory edge
if($root.Parent.FullName -ne $bin -or $root.LinkType){throw 'work'}
$log="$result\edge.txt"
$env:AST_METERS="$result\meters.csv"
$src=New-Item -ItemType Directory "$root\combo"
$i=0
foreach($panel in '01-easy','03-hard','04-random'){
    $f=Get-ChildItem -LiteralPath "..\AST948Bench1231\Baseline\$panel" -File -Recurse|Sort-Object Length -Descending|Select-Object -First 1
    if($f.LinkType -or $f.Length -ne 200000000){throw 'fixture'}
    [IO.File]::Copy($f.FullName,"$src\$i.bin",$false)
    ++$i
}
function Invoke-Run([string]$exe,[string]$name,[int]$threads,[string]$failure=''){
    $env:AST_CASE="$name,$threads"
    $p=[Diagnostics.Process]::new()
    $p.StartInfo.FileName="$bin\$exe.exe"
    $p.StartInfo.Arguments='compress "'+$src.FullName+'" --output "'+$root+'\'+$name+'.ast" --threads '+$threads
    $p.StartInfo.UseShellExecute=$false
    $p.StartInfo.CreateNoWindow=$true
    $p.StartInfo.RedirectStandardError=$true
    if(!$p.Start()){throw 'start'}
    if($name -eq 'interrupt'){
        $seen=0
        while(!$p.HasExited){
            $files=[IO.Directory]::GetFiles($root.FullName,'.fw3tmp-*')
            if($files.Count -eq 1){
                $n=[IO.FileInfo]::new($files[0]).Length
                if($n -ge 8MB -and $n -lt 350MB){
                    $seen=$n
                    $p.Kill()
                    break
                }
            }
            Start-Sleep -Milliseconds 2
        }
        if(!$seen -or !$p.WaitForExit(30000) -or !$p.ExitCode -or (Test-Path "$root\$name.ast")){throw 'stop'}
        $p.Dispose()
        $left=@(Get-ChildItem -LiteralPath $root -Force -Filter '.fw3tmp-*').Count
        "stopped=$seen pending=$left"|Add-Content $log -Encoding ascii
        return
    }
    if(!$p.WaitForExit(30000)){throw 'timeout'}
    $err=$p.StandardError.ReadToEnd()
    if($failure){
        if($p.ExitCode -ne 1 -or $err -notmatch $failure -or (Test-Path "$root\$name.ast")){throw "failure $name $err"}
        "$name rejected=1 published=0"|Add-Content $log -Encoding ascii
    }else{
        if($p.ExitCode -ne 0){throw "$name $err"}
        if($name -ne 'base'){
            & "$bin\equal.exe" "$root\base.ast" "$root\$name.ast" "$root\base.ast"|Out-Null
            if($LASTEXITCODE){throw 'mismatch'}
            "$name threads=$threads equal=1"|Add-Content $log -Encoding ascii
            if($name -ne 'after'){
                $f=Get-Item -LiteralPath "$root\$name.ast"
                if($f.LinkType -or $f.DirectoryName -ne $root.FullName){throw 'scope'}
                Remove-Item -LiteralPath $f.FullName
            }
        }
    }
    $p.Dispose()
    if(@(Get-ChildItem -LiteralPath $root -Force -Filter '.fw3tmp-*').Count){throw 'temporary'}
}
$before=@(Get-ChildItem $src -File|Get-FileHash|ForEach-Object Hash)
Invoke-Run fw3 base 20
foreach($i in 0..2){
    $lock=[IO.File]::Open("$src\$i.bin",'Open','Read','None')
    try{Invoke-Run trial "lock$i" 20 'open'}finally{$lock.Dispose()}
}
foreach($i in 1,2){
    $env:AST_FAIL_SAMPLE="$i"
    Invoke-Run inject "probe$i" 20 'sample fault'
}
$env:AST_FAIL_SAMPLE=''
Invoke-Run trial interrupt 20
Invoke-Run trial after 20
Invoke-Run audit logged 20
foreach($w in 1,3,4,8,32){Invoke-Run trial "t$w" $w}
& "$bin\fw3.exe" extract "$root\after.ast" --output "$root\verify" --threads 20 --on-conflict fail |Out-Null
if($LASTEXITCODE){throw 'restore'}
foreach($i in 0..2){
    $f=Get-Item "$src\$i.bin"
    $r=Get-Item "$root\verify\combo\$i.bin"
    if($r.LastWriteTimeUtc.Ticks -ne $f.LastWriteTimeUtc.Ticks -or (Get-FileHash $f.FullName).Hash -ne $before[$i]){throw 'modified'}
    & "$env:windir\system32\fc.exe" /b $f.FullName $r.FullName|Out-Null
    if($LASTEXITCODE){throw 'content'}
}
'source=1 restore=1 temporary=0'|Add-Content $log -Encoding ascii
Get-Content $log
Get-Content $env:AST_METERS
