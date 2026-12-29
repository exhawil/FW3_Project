param([string]$Baseline="$PSScriptRoot/../build/pre-rotation/fw3imgedit.exe",
      [string]$Candidate="$PSScriptRoot/../build/Release/fw3imgedit.exe")
$ErrorActionPreference='Stop'
$dir=New-Item -ItemType Directory -Path "$PSScriptRoot/../build/resample-$([guid]::NewGuid().ToString('N'))"
try {
    $src="$dir/source.fw3edit"
    $null=& $Baseline new 1031 769 00112233 $src gradient:linear:00123456:FFAABB44:0,0,1030,768 layer-add:Wash fill:80234152 select-ellipse:replace:31,27,851,567 select-save:Oval mask-from-selection:48 select-clear
    if($LASTEXITCODE){throw 'Fixture failed'}
    foreach($op in 'rotate:-32.7:expand:quality','rotate:59.2:clip:quality','rotate:0.1:expand:nearest',
        'rotate:90:clip:quality','resize:2121x1111:quality','resize:533x289:quality','resize:1531x261:quality',
        'resize:1x1:quality','resize:1x143:quality','resize:533x289:nearest',
        'rotate90','rotate90-ccw','rotate180','flip-x','flip-y','crop:13,17,803,633','canvas:1041x693:center') {
        $null=& $Baseline edit $src "$dir/before.fw3edit" $op
        if($LASTEXITCODE){throw "Baseline failed for $op"}
        $null=& $Candidate edit $src "$dir/after.fw3edit" $op
        if($LASTEXITCODE){throw "Candidate failed for $op"}
        if((Get-FileHash "$dir/before.fw3edit").Hash -ne (Get-FileHash "$dir/after.fw3edit").Hash){throw "Project bytes differ for $op"}
        "$op matched"
    }
}finally{
    Remove-Item -LiteralPath $dir.FullName -Recurse -Force
}
