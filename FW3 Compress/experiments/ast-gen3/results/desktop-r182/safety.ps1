param([string]$Result,[int]$Arm)
$ErrorActionPreference='Stop'
$bin=(Get-Location).Path
$env:AST_TRIAL=$Arm
$exe="$bin\trial.exe"
$work=New-Item -ItemType Directory disk
if($work.LinkType -or $work.Parent.FullName -ne $bin){throw 'location'}
$root=$work.FullName
$set='02-medium'
$src=(Get-Item "..\AST948Bench1231\Baseline\$set").FullName
$arc="$root\test.ast"
& "$bin\fw3.exe" compress $src --output $arc --threads 20
if($LASTEXITCODE){throw 'pack'}
$sha=(Get-FileHash $arc).Hash
function Start-Restore([string]$Name,[int]$Workers=20,[string]$Options=''){
    $p=[Diagnostics.Process]::new()
    $p.StartInfo.FileName=$exe
    $p.StartInfo.Arguments='extract "'+$arc+'" --output "'+$root+'\'+$Name+'" --threads '+$Workers+' --on-conflict fail '+$Options
    $p.StartInfo.UseShellExecute=$false
    $p.StartInfo.CreateNoWindow=$true
    $p.StartInfo.RedirectStandardError=$true
    if(!$p.Start()){throw 'start'}
    return $p
}
function Confirm-Status($p,[bool]$Ok){
    if(!$p.WaitForExit(30000)){throw 'timeout'}
    if(($p.ExitCode -eq 0) -ne $Ok){throw ('unexpected exit '+$p.StandardError.ReadToEnd())}
    $p.Dispose()
}
function Confirm-Clean([string]$Name){
    $items=@(Get-ChildItem -LiteralPath "$root\$Name" -Recurse -Force -File)
    foreach($file in $items){
        if($file.LinkType -or $file.Name -notmatch '^(000[0-9]|0010)\.bin$' -or
           $file.Length -ne (Get-Item -LiteralPath "$src\$($file.Name)").Length -or
           (Get-FileHash $file.FullName).Hash -ne (Get-FileHash "$src\$($file.Name)").Hash){throw "leftover $file"}
    }
    return $items.Count
}
$log="$Result\safety.txt"
$p=Start-Restore 'kill'
$seen=$false
while(!$p.HasExited){
    if([IO.File]::Exists("$root\kill\$set\0199.bin")){$seen=$true;$p.Kill();break}
    Start-Sleep -Milliseconds 2
}
Confirm-Status $p $false
if(!$seen){throw 'no open file'}
$pending=@(Get-ChildItem "$root\kill" -File -Force -Recurse -Filter '.fw3tmp-*').Count
if(@(Get-ChildItem "$root\kill" -File -Force -Recurse -Filter '*.bin'|Where-Object {$_.Length -eq 0}).Count){throw 'reservation'}
Confirm-Status (Start-Restore 'single' 1) $true
& "$bin\compare.exe" $src "$root\single\$set"
if($LASTEXITCODE){throw 'single mismatch'}
"kill observed=$seen temporaryBeforeRestart=$pending verifiedLargeAfterRestart=$(Confirm-Clean 'kill') single=1000"|Set-Content -Encoding ascii $log
Confirm-Status (Start-Restore 'pick' 20 "--include $set/0011.bin") $true
if(@(Get-ChildItem "$root\pick" -Recurse -File).Count -ne 1 -or (Get-FileHash "$root\pick\$set\0011.bin").Hash -ne (Get-FileHash "$src\0011.bin").Hash){throw 'selection'}
$old=New-Item -ItemType Directory "$root\conflict\$set" -Force
$marker=$old.FullName+'\0011.bin'
[IO.File]::WriteAllText($marker,'keep')
Confirm-Status (Start-Restore 'conflict') $false
if([IO.File]::ReadAllText($marker) -ne 'keep' -or @(Get-ChildItem "$root\conflict" -Recurse -File).Count -ne 1){throw 'overwrite'}
if((Get-FileHash $arc).Hash -ne $sha){throw 'archive'}
'selection=1 conflict=preserved archive=unchanged'|Add-Content -Encoding ascii $log
# Test an actual sharing error in the R183 overlapping read path. The
# parent keeps the archive read-only and releases its lock in finally.
$reader=[IO.File]::Open($arc,'Open','Read','ReadWrite')
try{
    $r=[IO.BinaryReader]::new($reader)
    $reader.Position=64
    foreach($group in 1..2){
        $count=$r.ReadUInt32()
        if($count -lt 1 -or $count -gt 48){throw 'group size'}
        $lengths=@(foreach($j in 1..$count){
            $length=$r.ReadUInt32()
            if($length -lt 2147483648){[long]$length}
        })
        $reader.Position+=8
        $total=[long]($lengths|Measure-Object -Sum).Sum
        if($total -lt 4MB -or $lengths.Count -lt 2){throw 'serial group'}
        $block=$reader.Position+$total-1
        $reader.Lock($block,1)
        try{
            $name="locked$group"
            $p=Start-Restore $name
            if(!$p.WaitForExit(30000)){throw 'read timeout'}
            $errorText=$p.StandardError.ReadToEnd()
            if($p.ExitCode -ne 1 -or $errorText -notmatch "(submit|complete) read"){throw "unexpected status $($p.ExitCode) $errorText"}
            $p.Dispose()
            $n=Confirm-Clean $name
            if($n -ne 0){throw 'published incomplete data'}
            "group=$group packets=$($lengths.Count) payload=$total blocked=$block stage=$($Matches[1]) rejected=yes remaining=$n"|Add-Content $log -Encoding ascii
        }finally{$reader.Unlock($block,1)}
        $reader.Position=$block+1
    }
}finally{$reader.Dispose()}
if((Get-FileHash $arc).Hash -ne $sha){throw 'archive'}
Confirm-Status (Start-Restore 'recovered' 20) $true
& "$bin\compare.exe" $src "$root\recovered\$set"
if($LASTEXITCODE){throw 'after unlock'}
'read_lock_released=1000 archive=unchanged'|Add-Content $log -Encoding ascii

# Flip a payload byte before the stream footer in our disposable archive.
$f=[IO.File]::Open($arc,'Open','ReadWrite','None')
try{
    $f.Position=16
    $pos=([IO.BinaryReader]::new($f)).ReadInt64()-9
    if($pos -lt 48 -or $pos -ge $f.Length){throw 'offset'}
    $f.Position=$pos
    $byte=$f.ReadByte()
    $f.Position=$pos
    $f.WriteByte(($byte -bxor 128))
}finally{$f.Dispose()}
Confirm-Status (Start-Restore 'corrupt') $false
"corruption=rejected verifiedLarge=$(Confirm-Clean 'corrupt')"|Add-Content -Encoding ascii $log
Get-Content $log
