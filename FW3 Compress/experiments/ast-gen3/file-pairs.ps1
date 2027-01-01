param([string]$Control,[string]$Candidate,[string]$Source,[string]$Work)
$ErrorActionPreference='Stop'
$readers=@((Resolve-Path -LiteralPath $Control).Path,(Resolve-Path -LiteralPath $Candidate).Path)
$inputPath=(Resolve-Path -LiteralPath $Source).Path
$original=(Get-FileHash -LiteralPath $inputPath).Hash
$dir=New-Item -ItemType Directory -Path $Work
$wire=Join-Path $dir.FullName 'trial.ag3'
$raw=Join-Path $dir.FullName 'trial.bin'
'trial,arm,source_hash,bytes,pack_ms,unpack_ms'
for($i=-1;$i -lt 4;$i++){
    foreach($arm in 0,1){
        $idx=($arm+[math]::Max(0,$i))%2
        $exe=$readers[$idx]
        $clock=[Diagnostics.Stopwatch]::StartNew()
        $null=& $exe pack $inputPath $wire
        if($LASTEXITCODE){throw 'pack failed'}
        $p=$clock.Elapsed.TotalMilliseconds
        $clock.Restart()
        $null=& $exe unpack $wire $raw
        if($LASTEXITCODE){throw 'unpack failed'}
        $u=$clock.Elapsed.TotalMilliseconds
        $null=& "$env:SystemRoot/System32/fc.exe" /b $inputPath $raw
        if($LASTEXITCODE){throw 'restored bytes differ'}
        $bytes=(Get-Item -LiteralPath $wire).Length
        [string]::Format([cultureinfo]::InvariantCulture,'{0},{1},{2},{3},{4:F4},{5:F4}',$i,$idx,$original,$bytes,$p,$u)
        Remove-Item -LiteralPath $wire,$raw
    }
}
if((Get-FileHash -LiteralPath $inputPath).Hash -ne $original){throw 'source changed'}
