param([int]$Id)
$ErrorActionPreference='Stop'
$bin=(Get-Item .).FullName
if($bin -ne "$env:USERPROFILE\Documents\FW3 Data\FW3 Transfer\Received\Gen3D$Id" -or (Get-Item .).LinkType){throw 'scope'}
$results=New-Item -ItemType Directory "ResultsGen3D$Id"
$root=New-Item -ItemType Directory disk
if($root.Parent.FullName -ne $bin -or $root.LinkType){throw 'scratch'}
$log="$results\safety.txt"
$src=New-Item -ItemType Directory "$root\layout"
$random=[Random]::new(9131)
$buf=[byte[]]::new(65536)
$random.NextBytes($buf)
function Write-TestFile([string]$Path,[long]$Bytes){
    $f=[IO.File]::Open($Path,'CreateNew','Write','None')
    try{
        while($Bytes){
            $random.NextBytes($buf)
            $n=[Math]::Min([long]$buf.Length,$Bytes)
            $f.Write($buf,0,[int]$n);$Bytes-=$n
        }
    }finally{$f.Dispose()}
}
$null=New-Item -ItemType Directory "$src\empty"
foreach($k in 0..1239){
    $n=if($k -eq 0){96MB+5}elseif($k -eq 1100){168MB+17}elseif($k -eq 51){16MB-1}elseif($k -eq 52){16MB}elseif($k -eq 53){16MB+1}elseif($k -eq 54){80MB-1}elseif($k -eq 55){80MB+1}elseif($k%19){$random.Next(1,17777)}else{0}
    Write-TestFile ("$src\"+$k.ToString('D4')+'.bin') $n
}
function Invoke-Pack([string]$Arm,[string]$Name,[int]$Workers){
    $p=[Diagnostics.Process]::new()
    $p.StartInfo.FileName="$bin\$Arm.exe"
    $p.StartInfo.Arguments='compress "'+$src.FullName+'" --output "'+$root+'\'+$Name+'.ast" --threads '+$Workers
    $p.StartInfo.UseShellExecute=$false
    $p.StartInfo.CreateNoWindow=$true
    $p.StartInfo.RedirectStandardError=$true
    if($Arm -eq 'gate'){$p.StartInfo.RedirectStandardInput=$true}
    if(!$p.Start()){throw 'start'}
    $p
}
function Wait-Pack($p,[int]$Expected){
    if(!$p.WaitForExit(30000)){throw 'timeout'}
    $msg=$p.StandardError.ReadToEnd()
    if($p.ExitCode -ne $Expected){throw ('status '+$p.ExitCode+' '+$msg)}
    if($Expected -eq 1 -and $msg -notmatch 'open'){throw ('failure '+$msg)}
    $p.Dispose()
}
function Confirm-Temporary {
    if(@(Get-ChildItem -LiteralPath $root -Force -File -Filter '.fw3tmp-*').Count){throw 'leftover temporary file'}
}
function Confirm-Archive([string]$Name){
    & "$env:windir\system32\fc.exe" /b "$root\base.ast" "$root\$Name.ast" |Out-Null
    if($LASTEXITCODE){throw ('archive difference '+$Name)}
}
Wait-Pack (Invoke-Pack fw3 base 20) 0
"sourceFiles=1240 bytes=$((Get-ChildItem $src -File|Measure-Object -Property Length -Sum).Sum) base=$((Get-FileHash "$root\base.ast").Hash)"|Set-Content $log -Encoding ascii
foreach($name in '0000','0900','1100','1190'){
    $lock=[IO.File]::Open("$src\$name.bin",'Open','Read','None')
    try{
        Wait-Pack (Invoke-Pack trial $name 20) 1
        if(Test-Path "$root\$name.ast"){throw 'published'}
        Confirm-Temporary
    }finally{$lock.Dispose()}
    "blocked=$name open_error=1 published=0 temporary=0"|Add-Content $log -Encoding ascii
}
$p=Invoke-Pack trial stopped 20
$seen=$false
while(!$p.HasExited){
    $p.Refresh()
    $pending=[IO.Directory]::GetFiles($root.FullName,'.fw3tmp-*')
    if($pending.Length -and ($p.HandleCount -gt 210 -or [IO.FileInfo]::new($pending[0]).Length -gt 8192)){
        $handles=$p.HandleCount
        $seen=$true
        $p.Kill()
        break
    }
    Start-Sleep -Milliseconds 2
}
if(!$seen -or !$p.WaitForExit(30000) -or !$p.ExitCode){throw 'termination'}
$p.Dispose()
if(Test-Path "$root\stopped.ast"){throw 'published partial'}
$before=@(Get-ChildItem $root -File -Force -Filter '.fw3tmp-*').Count
Wait-Pack (Invoke-Pack trial after 20) 0
Confirm-Temporary
Confirm-Archive after
"kill=observed handles=$handles temporary_before_restart=$before temporary_after_restart=0 archive_equal=1"|Add-Content $log -Encoding ascii
foreach($w in 1,3,4,5,8,32){
    Wait-Pack (Invoke-Pack trial "c$w" $w) 0
    Confirm-Archive "c$w"
    "threads=$w archive_equal=1"|Add-Content $log -Encoding ascii
}
& "$bin\fw3.exe" extract "$root\after.ast" --output "$root\verify" --threads 20 --on-conflict fail|Out-Null
if($LASTEXITCODE){throw 'release restore'}
$dst="$root\verify\layout"
if(!(Test-Path -LiteralPath "$dst\empty") -or @(Get-ChildItem $dst -File -Recurse).Count -ne 1240){throw 'entry count'}
foreach($f in Get-ChildItem $src -File){
    $g=Get-Item "$dst\$($f.Name)"
    if($f.Length -ne $g.Length -or $f.LastWriteTimeUtc.Ticks -ne $g.LastWriteTimeUtc.Ticks){throw 'metadata'}
    if($f.Length -lt 65536){
        if([Convert]::ToBase64String([IO.File]::ReadAllBytes($f.FullName)) -cne [Convert]::ToBase64String([IO.File]::ReadAllBytes($g.FullName))){throw 'content'}
    }else{
        & "$env:windir\system32\fc.exe" /b $f.FullName $g.FullName|Out-Null
        if($LASTEXITCODE){throw 'large content'}
    }
}
'release_restored=1240 byte_exact=1 timestamps=1 empty_dir=1'|Add-Content $log -Encoding ascii
# A separate build pauses one producer just after its speculative handle
# closes. Test only generated files from this run, never the original corpus.
$stamp=(Get-Item -LiteralPath $src.FullName).LastWriteTimeUtc
foreach($case in 'edit','replace','delete','resize'){
    $p=Invoke-Pack gate $case 20
    $ready=$p.StandardError.ReadLineAsync()
    try{
        if(!$ready.Wait(15000)){throw "gate timeout"}
        if($ready.Result -notmatch '^closed=([0-9]{4}\.bin)$'){throw "gate $($ready.Result)"}
        $f=Get-Item -LiteralPath (Join-Path $src.FullName $Matches[1])
        if($f.LinkType -or $f.DirectoryName -ne $src.FullName -or !$f.Length -or $f.Length -gt 131072){throw 'target'}
        $old=$f.LastWriteTimeUtc
        $orig=[IO.File]::ReadAllBytes($f.FullName)
        $data=$orig.Clone()
        $data[0]=$data[0] -bxor 1
        if($case -eq 'replace' -or $case -eq 'delete'){
            $park=Join-Path $root.FullName "$case.original"
            Move-Item -LiteralPath $f.FullName -Destination $park
        }
        if($case -ne 'delete'){
            if($case -eq 'resize'){$data=[byte[]]($data+42)}
            [IO.File]::WriteAllBytes($f.FullName,$data)
            [IO.File]::SetLastWriteTimeUtc($f.FullName,$old)
        }
        $p.StandardInput.WriteLine('G')
        $p.StandardInput.Flush()
        if(!$p.WaitForExit(30000)){throw 'gate timeout'}
        $msg=$p.StandardError.ReadToEnd()
        if($p.ExitCode -ne 1){throw "gate status $($p.ExitCode) $msg"}
        if($case -eq 'delete'){
            if($msg -notmatch 'open'){throw $msg}
        }elseif($msg -notmatch 'AST input changed after opening'){throw $msg}
        if(Test-Path -LiteralPath "$root\$case.ast"){throw 'premature publication'}
        Confirm-Temporary
        if($case -ne 'delete'){
            if([Convert]::ToBase64String([IO.File]::ReadAllBytes($f.FullName)) -cne [Convert]::ToBase64String($data)){throw 'edit lost'}
        }
        "$case rejected=1 published=0 temp=0 source_preserved=1"|Add-Content $log -Encoding ascii
        if($case -eq 'replace' -or $case -eq 'delete'){
            if($case -eq 'replace'){Remove-Item -LiteralPath $f.FullName}
            Move-Item -LiteralPath $park -Destination $f.FullName
        }else{
            [IO.File]::WriteAllBytes($f.FullName,$orig)
            [IO.File]::SetLastWriteTimeUtc($f.FullName,$old)
        }
    }finally{
        if(!$p.HasExited){$p.StandardInput.Close();$null=$p.WaitForExit(30000)}
        $p.Dispose()
    }
}
[IO.Directory]::SetLastWriteTimeUtc($src.FullName,$stamp)
Wait-Pack (Invoke-Pack trial restored 20) 0
Confirm-Archive restored
'after_changes archive_equal=1'|Add-Content $log -Encoding ascii
Get-Content $log
