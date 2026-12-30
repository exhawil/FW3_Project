param([string]$Baseline="$PSScriptRoot/../build/pre-tiles/fw3imgedit.exe",
      [string]$Candidate="$PSScriptRoot/../build/Release/fw3imgedit.exe")
$ErrorActionPreference='Stop'
$dir=New-Item -ItemType Directory -Path "$PSScriptRoot/../build/tiles-$([guid]::NewGuid().ToString('N'))"
try {
    foreach($size in 1,8,9,16,24,25,64){
        $steps=@('gradient:linear:FF2244CC:FFFF8833:0,0,260,193',
            "stroke:$size,70,15,ink:D911BB80:0,7;234,177;18,11",
            "clone:$($size):2,33:11,33;260,33;11,33",
            "clone:$size,65:15,113:2,113;255,113;128,113",
            'select-ellipse:replace:1,0,259,191',
            "clone:$size,80,60,smooth:1,10:21,17;242,175;18,20",
            'select-clear','layer-add:Retouch',
            "clone-merged:$size,80,20:23,23:4,7;244,183")
        foreach($build in 'Baseline','Candidate'){
            $exe=if($build -eq 'Baseline'){$Baseline}else{$Candidate}
            $null=& $exe new 261 194 FF123456 "$dir/$build.png" @steps
            if($LASTEXITCODE){throw "Render failed $build $size"}
        }
        if((Get-FileHash "$dir/Baseline.png").Hash -ne (Get-FileHash "$dir/Candidate.png").Hash){
            throw "Tile boundary mismatch at diameter $size"
        }
    }
    'Brush and clone tiles matched at all 7 diameters.'
    # Vary alignment, clip both ends, overlap the same segment and cover
    # transparent, translucent and opaque destinations.
    foreach($background in '00000000','80122588','FF123456'){
        foreach($size in 15,16,17,32,63,64,65,130){
            $steps=@("stroke:$size,70,30,smooth:BC4C7D99:0,0;260,193;253,37;1,193",
                     "stroke:$size,100,0,smooth:FF11BB80:259,12;0,12;259,12",
                     "stroke:$size,75,99,smooth:FE11BB80:151,0;151,193",
                     "stroke:$size,1,50,smooth:4022BBEF:127,0;127,193",
                     "stroke:$size,100,45,smooth:EE527711:252,185")
            foreach($build in 'Baseline','Candidate'){
                $exe=if($build -eq 'Baseline'){$Baseline}else{$Candidate}
                $null=& $exe new 261 194 $background "$dir/$build.fw3edit" @steps
                if($LASTEXITCODE){throw "Soft brush failed $build $background $size"}
            }
            if((Get-FileHash "$dir/Baseline.fw3edit").Hash -ne (Get-FileHash "$dir/Candidate.fw3edit").Hash){
                throw "Soft brush mismatch at $background $size"
            }
        }
    }
    'Soft round strokes matched at 8 diameters on 3 alpha backgrounds.'
    # Check repeated directed paths, overlapping AA edges, brush changes at
    # fixed coordinates, carry-over pigment and a clipped selection.
    $path='17,13;502,477;17,13;502,477;17,13;502,477;250,77;17,13;502,477'
    foreach($op in @(
        "stroke:11,85,100,smooth:CC3355FF:$path",
        "stroke:35,61,18,smooth:9944DD22:$path",
        "stroke:29,100,100,ink,0,12:FF010203:$path",
        "stroke:27,90,100,smooth,36,0:CCFC0304:$path",
        'stroke:52,80,100,ink:DD362271:17,13,2;502,477,9;17,13,2;502,477,9;17,13,22;502,477,52',
        "clone:27,90,60,smooth:4,12:$path"
    )){
        foreach($build in 'Baseline','Candidate'){
            $exe=if($build -eq 'Baseline'){$Baseline}else{$Candidate}
            $null=& $exe new 513 481 80334455 "$dir/$build.png" 'gradient:linear:80334455:FF49B1D7:0,0,512,480' 'select-ellipse:replace:7,8,502,468' $op
            if($LASTEXITCODE){throw "Retrace render failed $op"}
        }
        if((Get-FileHash "$dir/Baseline.png").Hash -ne (Get-FileHash "$dir/Candidate.png").Hash){
            throw "Retrace mismatch $op"
        }
    }
    'Repeated AA edges, soft brushes, grain, pickup, variable widths and clone matched.'
    # Offset selection storage, partial rows, complete holes and a one-pixel slit.
    foreach($cut in 31,63,64,65,127,128,129){
        $steps=@('gradient:linear:00334455:FF49B1D7:0,0,512,480',
            'select-lasso:replace:7,9;505,21;376,257;506,462;13,477;39,314',
            'select-rect:subtract:160,70,179,330',"select-rect:subtract:$cut,5,1,470",
            'stroke:130,12,30,smooth:BC4C7D99:0,108;512,119;0,128;512,140',
            'stroke:96,100,100,smooth:FFFFFFFF:0,258;512,254',
            'stroke:135,70,100,flat:ABDE1567:501,333,8;3,351,135',
            'stroke:65,100,100,ink:CC00FFFF:3,425;485,415')
        foreach($build in 'Baseline','Candidate'){
            $exe=if($build -eq 'Baseline'){$Baseline}else{$Candidate}
            $null=& $exe new 513 481 80334455 "$dir/$build.png" @steps
            if($LASTEXITCODE){throw "Masked stroke failed at slit $cut"}
        }
        if((Get-FileHash "$dir/Baseline.png").Hash -ne (Get-FileHash "$dir/Candidate.png").Hash){
            throw "Lasso mismatch at slit $cut"
        }
    }
    'Lasso strokes matched at seven slit positions.'
} finally {
    Remove-Item -LiteralPath $dir.FullName -Recurse -Force
}
