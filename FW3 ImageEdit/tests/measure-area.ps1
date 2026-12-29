param([string]$Baseline="$PSScriptRoot/../build/before68.exe",
      [string]$Candidate="$PSScriptRoot/../build/tests/Release/imageedit-resample-test.exe")
$ErrorActionPreference='Stop'
$hashes=@{}
$apps=@((Resolve-Path $Baseline).Path,(Resolve-Path $Candidate).Path)
foreach($run in 0,1,2,3){
    $index=@(0,1,1,0)[$run]
    $rows=& $apps[$index] --area-bench
    if($LASTEXITCODE -or $rows.Count -ne 5){throw "Area benchmark failed for $($apps[$index])"}
    foreach($row in $rows){
        if($row -notmatch '^([0-9]+x[0-9]+) ([0-9a-f]{8}) wall ([0-9.]+) CPU ([0-9.]+) ms$'){throw $row}
        $size=$Matches[1]
        if($run -and $hashes[$size] -ne $Matches[2]){throw "Pixel checksum changed for $size"}
        $hashes[$size]=$Matches[2]
        [pscustomobject]@{Pass=1+[int][math]::Floor($run/2);Build=@('Baseline','Candidate')[$index];Size=$size;
            WallMs=[double]$Matches[3];CpuMs=[double]$Matches[4];Checksum=$Matches[2]}
    }
}
