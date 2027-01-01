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
$sample=Get-ChildItem -LiteralPath "..\AST948Bench1231\Baseline\04-random" -Recurse -File | Sort-Object Length -Descending | Select-Object -First 1
if($sample.Length -lt 170MB -or $sample.LinkType){throw 'source'}
$path="$root\raw.bin"
[IO.File]::Copy($sample.FullName,$path,$false)
function Invoke-Run([string]$App,[string]$Name,[int]$Status,[int]$Threads=20){
    $dst="$root\$Name.ast"
    if(Test-Path -LiteralPath $dst){throw 'duplicate'}
    $p=[Diagnostics.Process]::new()
    $p.StartInfo.FileName="$bin\$App.exe"
    $p.StartInfo.Arguments='compress "'+$path+'" --output "'+$dst+'" --threads '+$Threads
    $p.StartInfo.UseShellExecute=$false
    $p.StartInfo.CreateNoWindow=$true
    $p.StartInfo.RedirectStandardError=$true
    if(!$p.Start() -or !$p.WaitForExit(30000)){throw 'timeout'}
    $err=$p.StandardError.ReadToEnd()
    if($p.ExitCode -ne $Status){throw "status $App $Name $($p.ExitCode) $err"}
    $p.Dispose()
    if($Status -and ($err -notmatch 'Not enough disk space.*112' -or (Test-Path -LiteralPath $dst))){throw "disk error $err"}
    if(@(Get-ChildItem -LiteralPath $root -Filter '.fw3tmp-*' -Force).Count){throw 'temp'}
}
function Clear-Result([string]$name){
    $f=Get-Item -LiteralPath "$root\$name.ast"
    if($f.DirectoryName -ne $root.FullName -or $f.LinkType){throw 'archive'}
    Remove-Item -LiteralPath $f.FullName
}
function Test-Size([long]$n,[int]$threads){
    $file=[IO.File]::Open($path,'Open','Write','None')
    try{$file.SetLength($n)}finally{$file.Dispose()}
    $hash=(Get-FileHash $path).Hash
    $env:AST_CASE="n$n-w$threads"
    Invoke-Run fw3 ref 0 $threads
    Invoke-Run trial clean 0 $threads
    Invoke-Run proof logged 0 $threads
    & "$bin\equal.exe" "$root\ref.ast" "$root\clean.ast" "$root\logged.ast"|Out-Null
    if($LASTEXITCODE -or (Get-FileHash $path).Hash -ne $hash){throw 'bytes'}
    $bytes=(Get-Item "$root\clean.ast").Length
    "n=$n threads=$threads size=$bytes tail=$($bytes%4096) equal=1 source=1"|Add-Content $log -Encoding ascii
    Clear-Result ref
    Clear-Result clean
    Clear-Result logged
    return $bytes
}
$size=Test-Size (161MB+117) 20
$hash=(Get-FileHash $path).Hash
foreach($point in 'packet','header','trim'){
    $env:AST_ERROR=$point
    $env:AST_CASE=$point
    Invoke-Run proof $point 1
    if((Get-FileHash $path).Hash -ne $hash){throw 'edit'}
    "inject=$point disk_full=112 published=0 temp=0 source=1"|Add-Content $log -Encoding ascii
}
$env:AST_ERROR=''
$offset=$size%4096
foreach($delta in 1,0,-1){$null=Test-Size (161MB+117-$offset+$delta) 20}
foreach($delta in 1,0,-1){$null=Test-Size (160MB+$delta) 8}
foreach($delta in 1,0,-1){$null=Test-Size (128MB+$delta) 4}
$null=Test-Size (80MB+1) 20
$null=Test-Size 0 20
Get-Content $log
Get-Content $env:AST_METERS
