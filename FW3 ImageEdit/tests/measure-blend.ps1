param(
    [string]$Baseline="$PSScriptRoot/../build/stage1/fw3imgedit.exe",
    [string]$Candidate="$PSScriptRoot/../build/Release/fw3imgedit.exe"
)
$ErrorActionPreference='Stop'
$root=New-Item -ItemType Directory -Path (Join-Path ([IO.Path]::GetTempPath()) ('fw3-blend-'+[guid]::NewGuid().ToString('N')))
$apps=@((Resolve-Path $Baseline).Path,(Resolve-Path $Candidate).Path)
try {
    $inputFile=Join-Path $root 'base.fw3edit'
    $null=& $Baseline new 3840 2160 804080C0 $inputFile layer-add:Top fill:80C04080 layer-opacity:50
    if($LASTEXITCODE){throw 'Fixture failed'}
    foreach($mode in 'normal','overlay','soft-light','subtract','divide'){
        $compare=$mode -in 'normal','overlay'
        $times=@{0=@();1=@()}
        foreach($i in 0..7){
            $order=if($compare){($i%2),(1-$i%2)}else{1}
            foreach($j in $order){
                $timer=[Diagnostics.Stopwatch]::StartNew()
                $null=& $apps[$j] edit $inputFile "$root/$j.fw3edit" "layer-mode:$mode" layer-merge-down
                $timer.Stop()
                if($LASTEXITCODE){throw "Merge failed for $mode"}
                if($i){$times[$j]+=$timer.Elapsed.TotalMilliseconds}
            }
            if($compare -and (Get-FileHash "$root/0.fw3edit").Hash -ne (Get-FileHash "$root/1.fw3edit").Hash){throw "Pixels changed for $mode"}
        }
        [pscustomobject]@{Mode=$mode;BaselineMs=if($compare){[math]::Round(($times[0]|Sort-Object)[3],1)}
            CandidateMs=[math]::Round(($times[1]|Sort-Object)[3],1)}
    }
}finally{
    foreach($file in '0.fw3edit','1.fw3edit','base.fw3edit'){Remove-Item -LiteralPath (Join-Path $root $file) -ErrorAction SilentlyContinue}
    Remove-Item -LiteralPath $root -ErrorAction SilentlyContinue
}
