param([string]$R6,[string]$R11,[string]$R12,[string]$Medium,[string]$Work,[switch]$Profile)
$ErrorActionPreference='Stop'
$dir=(New-Item -ItemType Directory -Path $Work).FullName
$inputFile=Join-Path $dir 'groups.bin'
$stream=[IO.File]::Open($inputFile,[IO.FileMode]::CreateNew,[IO.FileAccess]::Write)
try{
    for($i=0;$i -lt 1000;$i++){
        $src=[IO.File]::OpenRead((Join-Path $Medium ('{0:D4}.bin' -f $i)))
        try{$src.CopyTo($stream)}finally{$src.Dispose()}
    }
    if($stream.Length -ne 610000000){throw 'unexpected panel size'}
}finally{$stream.Dispose()}
try{
    $a=Join-Path $dir 'a.ag3'
    $b=Join-Path $dir 'b.ag3'
    $null=& $R11 pack $inputFile $a
    if($LASTEXITCODE){throw 'R11'}
    $null=& $R12 pack $inputFile $b
    if($LASTEXITCODE){throw 'R12'}
    $null=& "$env:SystemRoot/System32/fc.exe" /b $a $b
    if($LASTEXITCODE){throw 'wire changed'}
    if($Profile){
        $reports=foreach($exe in @($R6,$R11,$R12)){
            $packed=Join-Path $dir 'memory.ag3'
            $restored=Join-Path $dir 'memory.bin'
            foreach($op in 'pack','unpack'){
                $argsText=if($op -eq 'pack'){'pack "'+$inputFile+'" "'+$packed+'"'}
                     else{'unpack "'+$packed+'" "'+$restored+'"'}
                $p=Start-Process -FilePath (Resolve-Path -LiteralPath $exe).Path -ArgumentList $argsText -PassThru -WindowStyle Hidden
                try{
                    $peak=0L
                    while(!$p.WaitForExit(5)){
                        $p.Refresh()
                        try{$peak=[math]::Max($peak,$p.PeakWorkingSet64)}catch [InvalidOperationException]{}
                    }
                    if($p.ExitCode -ne 0 -or !$peak){throw 'profile'}
                    "$exe $op $peak"
                }finally{$p.Dispose()}
            }
            $null=& "$env:SystemRoot/System32/fc.exe" /b $inputFile $restored
            if($LASTEXITCODE){throw 'profile mismatch'}
            Remove-Item -LiteralPath $packed,$restored
        }
        $reports |Set-Content -Encoding ascii "$dir/working-set.txt"
        $bad=[IO.File]::OpenWrite($b)
        try{$bad.SetLength([long]($bad.Length/2))}finally{$bad.Dispose()}
        $ErrorActionPreference='Continue'
        & $R12 unpack $b $restored 2>$null
        $code=$LASTEXITCODE
        $ErrorActionPreference='Stop'
        if($code -ne 1 -or (Test-Path $restored) -or (Get-ChildItem $dir -Filter '*.part-*')){throw 'partial publication'}
        'truncated mid-stream rejected, no output or partial file' | Set-Content "$dir/truncated.txt"
    }
    Remove-Item -LiteralPath $a,$b
    $pair=Join-Path $PSScriptRoot 'file-pairs.ps1'
    & $pair $R11 $R12 $inputFile (Join-Path $dir 'reuse') |Set-Content -Encoding ascii "$dir/reuse.txt"
    & $pair $R6 $R12 $inputFile (Join-Path $dir 'full') |Set-Content -Encoding ascii "$dir/full.txt"
    & $pair $R6 $R12 (Join-Path $Medium '0000.bin') (Join-Path $dir 'single') |Set-Content -Encoding ascii "$dir/single.txt"
}finally{Remove-Item -LiteralPath $inputFile}
