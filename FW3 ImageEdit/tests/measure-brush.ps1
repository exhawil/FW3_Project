param(
    [string]$Baseline = "$PSScriptRoot/../build/quality-baseline/fw3imgedit.exe",
    [string]$Candidate = "$PSScriptRoot/../build/Release/fw3imgedit.exe",
    [ValidateRange(3,51)][int]$Runs=7,
    [ValidateSet('hairline','paint','soft','fixed32','fixed96','softGradient','softOverlap')]
    [string[]]$Scenarios=@('hairline','paint','soft','fixed32','fixed96'),
    [ValidateRange(1,100)][int]$SoftOpacity=70,[switch]$Ellipse
)
$ErrorActionPreference='Stop'
$root=New-Item -ItemType Directory -Path (Join-Path ([IO.Path]::GetTempPath()) ('fw3-brush-'+[guid]::NewGuid().ToString('N')))
$apps=@((Resolve-Path $Baseline).Path,(Resolve-Path $Candidate).Path)
try {
    foreach($scenario in $Scenarios) {
        $recipe=Join-Path $root 'brush.recipe'
        $count=if($scenario -eq 'hairline'){360}elseif($scenario -eq 'softOverlap'){1}else{44}
        $lines=for($i=0;$i -lt $count;$i++) {
            $y=80+($i*157)%6300
            $x=30+($i*113)%500
            $end=4180-$x
            $tip=@('smooth','ink','flat')[$i%3]
            switch($scenario) {
                'fixed32' {"stroke:32,100,100,smooth:FF763E20:$x,$y;$end,$($y+35)"}
                'fixed96' {"stroke:96,100,100,smooth:FF763E20:$x,$y;$end,$($y+35)"}
                'hairline' {"stroke:3,85,100,$($tip):C81B807C:$x,$y,1;$end,$($y+1111),3"}
                'paint' {"stroke:172,100,100,$($tip):CC763E20:$x,$y,172;2010,$($y+500),91;$end,$($y+1111),3"}
                'softOverlap' {
                    'gradient:linear:80306090:F0D0E0F0:0,0,4319,0'
                    $points=for($step=0;$step -le 110;$step++){
                        $column=if($step%2){4100}else{220}
                        "$column,$(1900+16*$step)"
                    }
                    "stroke:130,$SoftOpacity,30,smooth:BC4C7D99:"+($points -join ';')
                }
                'softGradient' {
                    if(!$i){'gradient:linear:80306090:F0D0E0F0:0,0,4319,0'}
                    "stroke:130,$SoftOpacity,30,smooth:BC4C7D99:$x,$y;$end,$($y+1111)"
                }
                'soft' {"stroke:130,$SoftOpacity,30,smooth:BC4C7D99:$x,$y;$end,$($y+1111)"}
            }
        }
        if($Ellipse){
            $lines=@('select-ellipse:replace:100,240,4120,6800')+$lines+@('select-clear')
        }
        $lines|Set-Content -LiteralPath $recipe -Encoding ascii
        $samples=@{0=@();1=@()}
        $cpu=@{0=@();1=@()}
        $peak=@{0=@();1=@()}
        for($i=0;$i -le $Runs;$i++) {
            foreach($j in ($i%2),(1-$i%2)) {
                $file=Join-Path $root "$j.fw3edit"
                $argsLine='new 4320 7680 00000000 "'+$file+'" --recipe "'+$recipe+'"'
                $proc=Start-Process $apps[$j] -ArgumentList $argsLine -WindowStyle Hidden -PassThru -RedirectStandardOutput "$root/log"
                try {
                    $high=0L
                    while(!$proc.WaitForExit(10)){
                        $proc.Refresh()
                        if(!$proc.HasExited){$high=[math]::Max($high,$proc.PeakWorkingSet64)}
                    }
                    $proc.WaitForExit()
                    if($proc.ExitCode){throw "Render failed for $scenario"}
                    if($i){
                        $samples[$j]+=($proc.ExitTime-$proc.StartTime).TotalMilliseconds
                        $cpu[$j]+=$proc.TotalProcessorTime.TotalMilliseconds
                        $peak[$j]+=$high
                    }
                } finally {$proc.Dispose()}
            }
            if((Get-FileHash "$root/0.fw3edit").Hash -ne (Get-FileHash "$root/1.fw3edit").Hash) {
                throw "Project bytes changed in $scenario"
            }
        }
        $middle=[math]::Floor($Runs/2)
        $medians=foreach($j in 0,1){($samples[$j]|Sort-Object)[$middle]}
        [pscustomobject]@{Scenario=$scenario;Runs=$Runs;BaselineMs=[math]::Round($medians[0],1);
            BaselineCpuMs=[math]::Round(($cpu[0]|Sort-Object)[$middle],1)
            CandidateCpuMs=[math]::Round(($cpu[1]|Sort-Object)[$middle],1)
            BaselinePeakMiB=[math]::Round(($peak[0]|Sort-Object)[$middle]/1MB,1)
            CandidatePeakMiB=[math]::Round(($peak[1]|Sort-Object)[$middle]/1MB,1)
            CandidateMs=[math]::Round($medians[1],1);DeltaPct=[math]::Round(100*($medians[1]/$medians[0]-1),1)}
    }
} finally {
    foreach($file in '0.fw3edit','1.fw3edit','brush.recipe','log') {
        Remove-Item -LiteralPath (Join-Path $root $file) -ErrorAction SilentlyContinue
    }
    Remove-Item -LiteralPath $root -ErrorAction SilentlyContinue
}
