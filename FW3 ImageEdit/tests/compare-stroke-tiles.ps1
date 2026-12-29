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
} finally {
    Remove-Item -LiteralPath $dir.FullName -Recurse -Force
}
