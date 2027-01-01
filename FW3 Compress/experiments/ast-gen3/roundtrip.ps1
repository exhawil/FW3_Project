# Use an empty scratch subdirectory on the benchmark machine.
param([string]$Program,[string]$Baseline,[string]$Work)
$ErrorActionPreference='Stop'
$exe=(Resolve-Path -LiteralPath $Program).Path
$base=(Resolve-Path -LiteralPath $Baseline).Path
$dir=New-Item -ItemType Directory -Path $Work
Push-Location -LiteralPath $dir.FullName
try{
    function Invoke-CheckedRoundtrip([string]$Source,[string]$Label){
        $hash=(Get-FileHash -LiteralPath $Source -Algorithm SHA256).Hash
        $t=[Diagnostics.Stopwatch]::StartNew()
        $packed=& $exe pack $Source "$Label.ag3"
        if($LASTEXITCODE){throw "pack $Label"}
        $encode=$t.Elapsed.TotalMilliseconds
        $t.Restart()
        $unpacked=& $exe unpack "$Label.ag3" "$Label.out"
        if($LASTEXITCODE){throw "unpack $Label"}
        $decode=$t.Elapsed.TotalMilliseconds
        if((Get-FileHash -LiteralPath "$Label.out").Hash -ne $hash -or
           (Get-FileHash -LiteralPath $Source).Hash -ne $hash){throw "SHA mismatch $Label"}
        "$Label $packed pack_ms=$encode unpack_ms=$decode sha256=$hash"
        Remove-Item -LiteralPath "$Label.out"
    }
    $medium=Join-Path $base '02-medium/0000.bin'
    $noise=Join-Path $base '04-random/0000.bin'
    Invoke-CheckedRoundtrip $medium 'medium'
    Remove-Item -LiteralPath medium.ag3
    # Exercise the output tail around the direct-I/O threshold and
    # a group boundary. Force a read error after writing a valid group.
    $noiseInput=[IO.File]::OpenRead($noise)
    try{
        foreach($size in @(4194303,4194304,4194305,4194815,4194816,4194817,4198399,4198400,4198401,83886081)){
            $file=[IO.File]::Open("$pwd/tail.bin",[IO.FileMode]::CreateNew,[IO.FileAccess]::Write)
            try{
                $noiseInput.Position=0
                $buf=New-Object byte[] (1MB)
                $left=$size
                while($left){
                    $n=$noiseInput.Read($buf,0,[math]::Min($left,$buf.Length))
                    if(!$n){throw 'short input'}
                    $file.Write($buf,0,$n)
                    $left-=$n
                }
            }finally{$file.Dispose()}
            Invoke-CheckedRoundtrip "$pwd/tail.bin" 'tail'
            if($size -gt 80MB){
                $cut=[IO.File]::OpenWrite("$pwd/tail.ag3")
                try{$cut.SetLength($cut.Length-9)}finally{$cut.Dispose()}
                $original=$ErrorActionPreference
                $ErrorActionPreference='Continue'
                & $exe unpack tail.ag3 incomplete.out 2>$null
                $exit=$LASTEXITCODE
                $ErrorActionPreference=$original
                if($exit -ne 1 -or (Test-Path incomplete.out) -or (Get-ChildItem -Filter '*.part-*')){throw 'truncation'}
                'truncated second group rejected, no output or partial file'
            }
            Remove-Item -LiteralPath tail.bin,tail.ag3
        }
    }finally{$noiseInput.Dispose()}
    [IO.File]::WriteAllBytes("$pwd/empty.bin",[byte[]]@())
    Invoke-CheckedRoundtrip "$pwd/empty.bin" 'empty'
    $stream=[IO.File]::Create("$pwd/mix.bin")
    try{
        $a=[IO.File]::OpenRead($noise)
        try{
            $v=New-Object byte[] (4MB)
            if($a.Read($v,0,$v.Length) -ne $v.Length){throw 'source'}
            $stream.Write($v,0,$v.Length)
            $stream.Write($v,0,2MB)
            $stream.Write((New-Object byte[] (2MB)),0,2MB)
            $stream.Write($v,0,$v.Length)
            $stream.Write($v,0,131071)
        }finally{$a.Dispose()}
    }finally{$stream.Dispose()}
    Invoke-CheckedRoundtrip "$pwd/mix.bin" 'mix'
    $wire=[IO.File]::ReadAllBytes("$pwd/mix.ag3")
    $saved=(Get-FileHash mix.bin).Hash
    # The expected failure must not touch an existing file or leave partial output.
    $old=$ErrorActionPreference
    $ErrorActionPreference='Continue'
    & $exe unpack mix.ag3 mix.bin 2>$null
    $code=$LASTEXITCODE
    $ErrorActionPreference=$old
    if(!$code -or (Get-FileHash mix.bin).Hash -ne $saved){throw 'overwrite'}
    $rejected=0
    foreach($pos in @(0,8,16,20,32,[int]($wire.Length/2),($wire.Length-1))){
        $wire[$pos]=$wire[$pos] -bxor 1
        [IO.File]::WriteAllBytes("$pwd/bad.ag3",$wire)
        $wire[$pos]=$wire[$pos] -bxor 1
        $ErrorActionPreference='Continue'
        & $exe unpack bad.ag3 bad.out 2>$null
        $code=$LASTEXITCODE
        $ErrorActionPreference=$old
        if(!$code -or (Test-Path -LiteralPath bad.out) -or (Get-ChildItem -Filter '*.part-*')){throw "corrupt $pos"}
        $rejected++
    }
    "rejected=$rejected overwrite-protected"
    Remove-Item -LiteralPath bad.ag3,mix.bin,mix.ag3,empty.bin,empty.ag3
}finally{Pop-Location}
