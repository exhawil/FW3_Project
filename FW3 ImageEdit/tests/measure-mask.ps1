param(
    [string]$Baseline="$PSScriptRoot/../build/stage2/fw3imgedit.exe",
    [string]$Candidate="$PSScriptRoot/../build/Release/fw3imgedit.exe"
)
$ErrorActionPreference='Stop'
$root=New-Item -ItemType Directory -Path (Join-Path ([IO.Path]::GetTempPath()) ('fw3-mask-'+[guid]::NewGuid().ToString('N')))
$apps=@((Resolve-Path $Baseline).Path,(Resolve-Path $Candidate).Path)
$times=@{0=@();1=@()}
$peaks=@{0=@();1=@()}
try {
    foreach($i in 0..7){
        foreach($j in ($i%2),(1-$i%2)){
            $ops=if($j){'mask-from-selection:64'}else{'mask-set mask-feather:64'}
            $argsLine="new 4320 7680 80335577 `"$root/$j.fw3edit`" select-rect:replace:120,100,4100,7450 $ops"
            $proc=Start-Process -FilePath $apps[$j] -ArgumentList $argsLine -WindowStyle Hidden -PassThru -RedirectStandardOutput "$root/log"
            $peak=0
            while(!$proc.WaitForExit(10)){
                $proc.Refresh()
                if(!$proc.HasExited){$peak=[math]::Max([long]$peak,$proc.PeakWorkingSet64)}
            }
            $proc.WaitForExit()
            if($proc.ExitCode){throw "Mask failed for $j"}
            if($i){$times[$j]+=($proc.ExitTime-$proc.StartTime).TotalMilliseconds;$peaks[$j]+=$peak}
            $proc.Dispose()
        }
        if((Get-FileHash "$root/0.fw3edit").Hash -ne (Get-FileHash "$root/1.fw3edit").Hash){throw 'Mask bytes differ'}
    }
    foreach($j in 0,1){
        [pscustomobject]@{App=$apps[$j];Milliseconds=[math]::Round(($times[$j]|Sort-Object)[3],1)
            PeakMiB=[math]::Round(($peaks[$j]|Sort-Object)[3]/1MB,1)}
    }
} finally {
    foreach($file in '0.fw3edit','1.fw3edit','log'){Remove-Item -LiteralPath (Join-Path $root $file) -ErrorAction SilentlyContinue}
    Remove-Item -LiteralPath $root -ErrorAction SilentlyContinue
}
