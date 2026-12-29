param([string]$Baseline="$PSScriptRoot/../build/stripe64/package/fw3imgedit.exe",
      [string]$Candidate="$PSScriptRoot/../build/Release/fw3imgedit.exe",
      [switch]$SkipTiming,[switch]$Reverse,[switch]$Thin)
$ErrorActionPreference='Stop'
$apps=@((Resolve-Path $Baseline).Path,(Resolve-Path $Candidate).Path)
$root=New-Item -ItemType Directory -Path "$PSScriptRoot/../build/resize-$([guid]::NewGuid())"
try {
    $png="$root/alpha.png"
    $jpg="$root/odd.jpg"
    $project="$root/layers.fw3edit"
    & $Baseline new 4320 7680 FF123456 $png gradient:linear:00345678:FFAC2356:0,0,4319,7679
    if($LASTEXITCODE){throw 'PNG fixture failed'}
    & $Baseline new 4097 2301 FF112233 $jpg gradient:linear:FF765432:FFAC2356:0,0,4096,2300
    if($LASTEXITCODE){throw 'JPEG fixture failed'}
    & $Baseline new 105 79 FF112233 $project layer-add:Wash fill:80445566
    if($LASTEXITCODE){throw 'Layer fixture failed'}
    foreach($src in $png,$jpg,$project){
        $ext=if($src -eq $project){'fw3edit'}else{'png'}
        foreach($op in 'resize:1x1','resize:231x119:nearest','resize:419x657:quality','resize:1x1:quality',
                       'resize:5x2:quality','resize:113x3:quality','resize:432x1:quality',''){
            $recipe=@($op,'invert')|Where-Object {$_}
            [IO.File]::WriteAllLines("$root/ops.txt",[string[]]$recipe)
            foreach($j in 0,1){
                $dest="$root/$j.$ext"
                if($j -and $op -like '*nearest'){
                    $recipe | & $apps[$j] edit $src $dest --recipe - | Out-Null
                }else{
                    & $apps[$j] edit $src $dest --recipe "$root/ops.txt" | Out-Null
                }
                if($LASTEXITCODE){throw "Edit failed $src $op"}
            }
            if((Get-FileHash "$root/0.$ext").Hash -ne (Get-FileHash "$root/1.$ext").Hash){throw "Mismatch $src $op"}
        }
    }
    $guard="$root/guard.png"
    Copy-Item $png $guard
    & $Candidate edit $jpg $guard resize:0x1 2>$null | Out-Null
    if(!$LASTEXITCODE -or (Get-FileHash $guard).Hash -ne (Get-FileHash $png).Hash){throw 'Invalid resize overwrote output'}
    $damaged="$root/truncated.png"
    $bytes=[IO.File]::ReadAllBytes($png)
    [IO.File]::WriteAllBytes($damaged,[byte[]]$bytes[0..[int]($bytes.Length*0.8)])
    foreach($op in 'resize:1x1:nearest','resize:401x711:quality','resize:1x1:quality','resize:113x3:quality'){
        & $Candidate edit $damaged $guard $op 2>$null | Out-Null
        if(!$LASTEXITCODE -or (Get-FileHash $guard).Hash -ne (Get-FileHash $png).Hash){throw "Truncated PNG accepted or output changed $op"}
    }
    '24 recipe comparisons, invalid resize and truncated PNG protection passed'
    if(!$SkipTiming){
        $opts=@{Baseline=$Baseline;Candidate=$Candidate;Formats=@('png');Reverse=$Reverse}
        if($Thin){
            foreach($size in '1x1','5x2','113x3','401x711'){
                & "$PSScriptRoot/measure-output.ps1" @opts -SourcePath $png -Operations "resize:${size}:quality" -Batch
            }
            & "$PSScriptRoot/measure-output.ps1" @opts -SourcePath $jpg -ExportSize '401x1'
            return
        }
        foreach($mode in 'quality','nearest'){
            & "$PSScriptRoot/measure-output.ps1" @opts -SourcePath $png -Operations "resize:401x711:$mode" -Batch
            & "$PSScriptRoot/measure-output.ps1" @opts -SourcePath $jpg -Operations "resize:401x711:$mode"
        }
    }
} finally {
    Remove-Item -LiteralPath $root.FullName -Recurse -Force
}
