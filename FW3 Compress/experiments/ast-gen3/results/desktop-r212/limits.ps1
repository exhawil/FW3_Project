param([int]$Id)
$ErrorActionPreference='Stop'
$bin=(Get-Item .).FullName
if($bin -ne "$env:USERPROFILE\Documents\FW3 Data\FW3 Transfer\Received\Gen3D$Id" -or (Get-Item .).LinkType){throw 'scope'}
$result=New-Item -ItemType Directory "ResultsGen3D$Id"
$log="$result\limits.txt"
$root=New-Item -ItemType Directory edge
if($root.Parent.FullName -ne $bin -or $root.LinkType){throw 'work'}
$src=New-Item -ItemType Directory "$root\limit"
$big="$src\0000.bin"
$random=[Random]::new(481)
$buf=[byte[]]::new(4096)
foreach($i in 1..160){
    $random.NextBytes($buf)
    [IO.File]::WriteAllBytes(("$src\"+$i.ToString('D4')+'.bin'),$buf)
}
function Invoke-Check([string]$App,[string]$Name,[int]$Status){
    $p=[Diagnostics.Process]::new()
    $p.StartInfo.FileName="$bin\$App.exe"
    $p.StartInfo.Arguments='compress "'+$src.FullName+'" --output "'+$root+'\'+$Name+'.ast" --threads 20'
    $p.StartInfo.UseShellExecute=$false
    $p.StartInfo.CreateNoWindow=$true
    $p.StartInfo.RedirectStandardError=$true
    if(!$p.Start() -or !$p.WaitForExit(30000)){throw 'start or timeout'}
    $message=$p.StandardError.ReadToEnd()
    if($p.ExitCode -ne $Status){throw "wrong status $App $Name $($p.ExitCode) $message"}
    $p.Dispose()
    $message
}
foreach($delta in -1,0,1){
    $f=[IO.File]::Open($big,'OpenOrCreate','Write','None')
    try{$f.SetLength(192MB-160*4096+$delta)}finally{$f.Dispose()}
    $null=Invoke-Check fw3 "base$delta" 0
    $msg=Invoke-Check proof "diag$delta" 0
    $used=$msg -match '^suffix=160 bytes='
    if($used -ne ($delta -le 0)){throw "limit $delta $msg"}
    $null=Invoke-Check trial "test$delta" 0
    & "$bin\equal.exe" "$root\base$delta.ast" "$root\diag$delta.ast" "$root\test$delta.ast"
    if($LASTEXITCODE){throw "mismatch $delta"}
    "delta=$delta ahead=$used bytes_equal=1"|Add-Content $log -Encoding ascii
    if($delta -eq 0){
        $target=Join-Path $src.FullName '0160.bin'
        $locked=[IO.File]::Open($target,'Open','Read','Read')
        try{
            $locked.Lock(4095,1)
            foreach($arm in 'trial','proof'){
                $msg=Invoke-Check $arm "locked$arm" 1
                if($msg -notmatch 'read' -or ($arm -eq 'proof' -and $msg -notmatch 'suffix=160 ')){throw "unverified failure $msg"}
                if((Test-Path "$root\locked$arm.ast") -or @(Get-ChildItem $root -Force -Filter '.fw3tmp-*').Count){throw 'residue'}
                "$arm read_failed=1 published=0 temp=0"|Add-Content $log -Encoding ascii
            }
        }finally{$locked.Dispose()}
        $null=Invoke-Check trial 'after' 0
        & "$bin\equal.exe" "$root\base0.ast" "$root\after.ast" "$root\test0.ast"
        if($LASTEXITCODE){throw 'recovery'}
        'unlocked_exact=1'|Add-Content $log -Encoding ascii
    }
}
$f=[IO.File]::Open("$root\after.ast",'Open','ReadWrite','None')
try{$f.Position=[long]($f.Length/2);$ch=$f.ReadByte();$f.Position--; $f.WriteByte($ch -bxor 1)}finally{$f.Dispose()}
& "$bin\equal.exe" "$root\base0.ast" "$root\test0.ast" "$root\after.ast"
if($LASTEXITCODE -ne 6){throw 'negative'}
& "$bin\equal.exe" "$root\base0.ast" "$src\0001.bin" "$root\test0.ast"
if($LASTEXITCODE -ne 3){throw 'length'}
'comparator_rejects_edit_and_wrong_length=1'|Add-Content $log -Encoding ascii
Get-Content $log
