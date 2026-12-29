param(
    [string]$Baseline="$PSScriptRoot/../build/perf-base/fw3imgedit.exe",
    [string]$Candidate="$PSScriptRoot/../build/Release/fw3imgedit.exe",
    [string]$SourcePath,[switch]$Reverse,[switch]$PickObject,
    [string[]]$Queries=@('2160 3840','250 3860 25','4319 7679 25 1')
)
$ErrorActionPreference='Stop'
$root=New-Item -ItemType Directory -Path (Join-Path ([IO.Path]::GetTempPath()) ('fw3-sample-'+[guid]::NewGuid().ToString('N')))
$apps=@((Resolve-Path $Baseline).Path,(Resolve-Path $Candidate).Path)
$src=Join-Path $root 'base.fw3edit'
try {
    if($SourcePath){$src=(Resolve-Path -LiteralPath $SourcePath).Path}
    else{
    $null=& $Baseline new 4320 7680 FF14536D $src gradient:linear:FF213549:FFF5A863:0,0,4319,7679 layer-add:Wash fill:80505152 select-ellipse:replace:240,800,3800,6100 select-save:Oval mask-from-selection:48 select-clear vector-add:shape:rect-fill:pixel:1:FF4488CC:2050,3780,2280,3920
    if($LASTEXITCODE){throw 'Fixture failed'}
    }
    $verb=if($PickObject){'pick-object'}else{'sample'}
    if($PickObject -and !$PSBoundParameters.ContainsKey('Queries')){$Queries=@('2160 3840','2049 3840 25','4319 7679 25')}
    foreach($query in $Queries){
        if($query -notmatch '^\d+ \d+( \d+){0,2}$'){throw "Invalid sample query $query"}
        $samples=@{0=@();1=@()}
        foreach($i in 0..7){
            $first=($i+[int]$Reverse.IsPresent)%2
            foreach($j in $first,(1-$first)){
                $proc=Start-Process -FilePath $apps[$j] -ArgumentList "$verb `"$src`" $query" -WindowStyle Hidden -PassThru -RedirectStandardOutput "$root/$j.json"
                $peak=0L
                while(!$proc.WaitForExit(2)){
                    $proc.Refresh()
                    if(!$proc.HasExited){$peak=[math]::Max($peak,$proc.PeakWorkingSet64)}
                }
                $proc.WaitForExit()
                if($proc.ExitCode){throw "Read failed for $query"}
                if($i){$samples[$j]+=[pscustomobject]@{Ms=($proc.ExitTime-$proc.StartTime).TotalMilliseconds;Peak=$peak;Cpu=$proc.TotalProcessorTime.TotalMilliseconds}}
                $proc.Dispose()
            }
            if((Get-FileHash "$root/0.json").Hash -ne (Get-FileHash "$root/1.json").Hash){throw "$verb changed for $query"}
        }
        foreach($j in 0,1){
            [pscustomobject]@{Query=$query;Build=@('Baseline','Candidate')[$j];Milliseconds=[math]::Round(($samples[$j].Ms|Sort-Object)[3],1)
                CpuMs=[math]::Round(($samples[$j].Cpu|Sort-Object)[3],1)
                PeakMiB=[math]::Round(($samples[$j].Peak|Sort-Object)[3]/1MB,1)}
        }
    }
} finally {
    foreach($file in '0.json','1.json','base.fw3edit'){Remove-Item -LiteralPath (Join-Path $root $file) -ErrorAction SilentlyContinue}
    Remove-Item -LiteralPath $root -ErrorAction SilentlyContinue
}
