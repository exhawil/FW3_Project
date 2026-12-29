param(
    [string]$Baseline="$PSScriptRoot/../build/stage5/fw3imgedit.exe",
    [string]$Candidate="$PSScriptRoot/../build/Release/fw3imgedit.exe",
    [ValidateSet('fw3edit','png','jpg','bmp','tiff')][string[]]$Formats=@('fw3edit','png','jpg'),
    [string[]]$Operations=@(),
    [ValidateNotNullOrEmpty()][string]$SourcePath,
    [switch]$Export,[switch]$Batch,[switch]$ComparePngPixels,
    [ValidatePattern('^\d+x\d+$')][string]$ExportSize,
    [switch]$Reverse
)
$ErrorActionPreference='Stop'
$root=New-Item -ItemType Directory -Path (Join-Path ([IO.Path]::GetTempPath()) ('fw3-output-'+[guid]::NewGuid().ToString('N')))
$apps=@((Resolve-Path $Baseline).Path,(Resolve-Path $Candidate).Path)
$src=Join-Path $root 'base.fw3edit'
try {
    if($SourcePath){
        $src=(Resolve-Path -LiteralPath $SourcePath).Path
    }else{
        $null=& $Baseline new 4320 7680 FF14536D $src gradient:linear:FF213549:FFF5A863:0,0,4319,7679 layer-add:Wash fill:80505152 select-ellipse:replace:240,800,3800,6100 select-save:Oval mask-from-selection:48 select-clear vector-add:shape:rect-fill:pixel:1:FF4488CC:2050,3780,2280,3920
        if($LASTEXITCODE){throw 'Fixture failed'}
    }
    if($Batch){
        if($ExportSize -or $Export){throw 'Batch and Export are mutually exclusive'}
        $folder=New-Item -ItemType Directory -Path "$root/input"
        Copy-Item -LiteralPath $src -Destination $folder.FullName
        [IO.File]::WriteAllLines("$root/recipe.txt",[string[]]$Operations)
    }
    foreach($ext in $Formats){
        $cpu=@{0=@();1=@()}
        $times=@{0=@();1=@()}
        $peaks=@{0=@();1=@()}
        foreach($i in 0..7){
            $first=($i+[int]$Reverse.IsPresent)%2
            foreach($j in $first,(1-$first)){
                $argsLine="edit `"$src`" `"$root/$j.$ext`""
                if($Batch){
                    $argsLine="batch `"$folder`" `"$root`" `"$root/recipe.txt`" --format $ext"
                }elseif($ExportSize -or $Export){
                    if($Operations.Count -or $ext -eq 'fw3edit'){throw 'Export requires a raster format and no edit commands'}
                    $argsLine="export `"$src`" `"$root/$j.$ext`" $ExportSize"
                }
                foreach($op in $Operations){
                    if($op -notmatch '^(rotate|resize):[-.0-9a-z:]+$'){throw "Unexpected transform $op"}
                    if(!$Batch){$argsLine+=' '+$op}
                }
                $proc=Start-Process -FilePath $apps[$j] -ArgumentList $argsLine -WindowStyle Hidden -PassThru -RedirectStandardOutput "$root/log"
                $peak=0
                while(!$proc.WaitForExit(10)){
                    $proc.Refresh()
                    if(!$proc.HasExited){$peak=[math]::Max([long]$peak,$proc.PeakWorkingSet64)}
                }
                $proc.WaitForExit()
                if($proc.ExitCode){throw "Write failed for $ext"}
                if($Batch){
                    $item=Join-Path $root ("$([IO.Path]::GetFileName($src)).$ext")
                    [IO.File]::Move($item,"$root/$j.$ext",$true)
                }
                if($i){$cpu[$j]+=$proc.TotalProcessorTime.TotalMilliseconds}
                if($i){$times[$j]+=($proc.ExitTime-$proc.StartTime).TotalMilliseconds;$peaks[$j]+=$peak}
                $proc.Dispose()
            }
            if($ext -eq 'png' -and $ComparePngPixels){
                & "$PSScriptRoot/../build/tests/Release/imageedit-png-test.exe" --compare "$root/0.png" "$root/1.png"
                if($LASTEXITCODE){throw 'PNG pixel mismatch'}
            }elseif((Get-FileHash "$root/0.$ext").Hash -ne (Get-FileHash "$root/1.$ext").Hash){throw "Output bytes differ for $ext"}
        }
        foreach($j in 0,1){
            [pscustomobject]@{Format=$ext;Operations=if($Batch){("batch "+($Operations -join ' ')).Trim()}elseif($ExportSize -or $Export){"export $ExportSize"}else{$Operations -join ' '};Build=@('Baseline','Candidate')[$j];Milliseconds=[math]::Round(($times[$j]|Sort-Object)[3],1)
                CpuMs=[math]::Round(($cpu[$j]|Sort-Object)[3],1)
                PeakMiB=[math]::Round(($peaks[$j]|Sort-Object)[3]/1MB,1);Bytes=(Get-Item "$root/$j.$ext").Length}
        }
    }
} finally {
    Remove-Item -LiteralPath $root.FullName -Recurse -Force
}
