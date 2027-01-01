param([int]$Id)
$ErrorActionPreference='Stop'
$bin=(Get-Item .).FullName
if($bin -ne "$env:USERPROFILE\Documents\FW3 Data\FW3 Transfer\Received\Gen3D$Id" -or (Get-Item .).LinkType){throw 'scope'}
$root=New-Item -ItemType Directory 'edge'
if($root.Parent.FullName -ne $bin -or $root.LinkType){throw 'scratch'}
$src=New-Item -ItemType Directory "$root\chunks"
$log="$bin\ResultsGen3D$Id\suffix.txt"
$big="$src\0000.bin"
$blob=[IO.File]::Open($big,'CreateNew','Write','None')
try{$blob.SetLength(160MB+37)}finally{$blob.Dispose()}
$random=[Random]::new(16752)
foreach($n in 1..129){
    $buf=[byte[]]::new($(if($n%10){4093}else{0}))
    $random.NextBytes($buf)
    [IO.File]::WriteAllBytes(("$src\"+$n.ToString('D4')+'.bin'),$buf)
    if($n -lt 127){continue}
    foreach($threads in 7,8,20){
        $base="$root\a$n-$threads.ast"
        & "$bin\fw3.exe" compress $src.FullName --output $base --threads $threads |Out-Null
        if($LASTEXITCODE){throw 'ref'}
        foreach($arm in 'trial','proof'){
            $dest="$root\$arm$n-$threads.ast"
            $p=[Diagnostics.Process]::new()
            $p.StartInfo.FileName="$bin\$arm.exe"
            $p.StartInfo.Arguments='compress "'+$src.FullName+'" --output "'+$dest+'" --threads '+$threads
            $p.StartInfo.UseShellExecute=$false
            $p.StartInfo.CreateNoWindow=$true
            $p.StartInfo.RedirectStandardError=$true
            if(!$p.Start() -or !$p.WaitForExit(30000)){throw 'start or timeout'}
            $msg=$p.StandardError.ReadToEnd()
            if($p.ExitCode){throw $msg}
            $p.Dispose()
            if($arm -eq 'proof'){
                $used=$msg -match "^suffix=$n bytes="
                if($used -ne ($threads -ge 8 -and $n -ge 128)){throw "path $n $threads $msg"}
            }
            & "$env:windir\System32\fc.exe" /b $base $dest|Out-Null
            if($LASTEXITCODE){throw 'bytes'}
        }
        "n=$n workers=$threads ahead=$used clean_equal=1 proof_equal=1"|Add-Content $log -Encoding ascii
    }
}
$locked=[IO.File]::Open("$src\0129.bin",'Open','Read','None')
try{
    $p=[Diagnostics.Process]::new()
    $p.StartInfo.FileName="$bin\proof.exe"
    $p.StartInfo.Arguments='compress "'+$src.FullName+'" --output "'+$root+'\bad.ast" --threads 20'
    $p.StartInfo.UseShellExecute=$false
    $p.StartInfo.CreateNoWindow=$true
    $p.StartInfo.RedirectStandardError=$true
    if(!$p.Start() -or !$p.WaitForExit(30000)){throw 'start or timeout'}
    $msg=$p.StandardError.ReadToEnd()
    if($p.ExitCode -ne 1 -or $msg -notmatch 'suffix=129 ' -or $msg -notmatch 'open'){throw "bad lock $msg"}
    $p.Dispose()
    if((Test-Path "$root\bad.ast") -or @(Get-ChildItem $root -Force -Filter '.fw3tmp-*').Count){throw 'leftover'}
    'locked_suffix=129 rejected=1 published=0 temp=0'|Add-Content $log -Encoding ascii
}finally{$locked.Dispose()}
Get-Content $log
