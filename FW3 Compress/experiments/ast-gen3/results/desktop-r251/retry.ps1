param([int]$Id)
$ErrorActionPreference='Stop'
$bin=(Get-Item .).FullName
if($bin -ne "$env:USERPROFILE\Documents\FW3 Data\FW3 Transfer\Received\Gen3D$Id" -or (Get-Item .).LinkType){throw 'scope'}
$result=New-Item -ItemType Directory "ResultsGen3D$Id"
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
$hash=(Get-FileHash $path).Hash
$env:AST_CASE='kill'
$p=[Diagnostics.Process]::new()
$p.StartInfo.FileName="$bin\trial.exe"
$p.StartInfo.Arguments='compress "'+$path+'" --output "'+$root+'\stopped.ast" --threads 20'
$p.StartInfo.UseShellExecute=$false
$p.StartInfo.CreateNoWindow=$true
if(!$p.Start()){throw 'start'}
$observed=0L
while(!$p.HasExited){
    $files=[IO.Directory]::GetFiles($root.FullName,'.fw3tmp-*')
    if($files.Length -eq 1){
        $n=[IO.FileInfo]::new($files[0]).Length
        if($n -ge 8MB -and $n -lt $sample.Length){
            $observed=$n
            $p.Kill()
            break
        }
    }
    Start-Sleep -Milliseconds 1
}
if(!$observed -or !$p.WaitForExit(15000) -or !$p.ExitCode -or (Test-Path "$root\stopped.ast")){throw 'termination'}
$p.Dispose()
$before=@(Get-ChildItem -LiteralPath $root -Force -File -Filter '.fw3tmp-*').Count
Invoke-Run trial after 0
Invoke-Run proof logged 0
Invoke-Run fw3 release 0
& "$bin\equal.exe" "$root\after.ast" "$root\logged.ast" "$root\release.ast"|Out-Null
if($LASTEXITCODE -or (Get-FileHash $path).Hash -ne $hash){throw 'mismatch'}
& "$bin\fw3.exe" extract "$root\after.ast" --output "$root\verify" --threads 20 --on-conflict fail |Out-Null
if($LASTEXITCODE){throw 'extract'}
& "$env:windir\system32\fc.exe" /b $path "$root\verify\after\raw.bin"|Out-Null
if($LASTEXITCODE){throw 'verify'}
"observed=$observed before=$before after=0 source=1 equal=1 restored=1"|Set-Content $log -Encoding ascii
Get-Content $log
Get-Content $env:AST_METERS
