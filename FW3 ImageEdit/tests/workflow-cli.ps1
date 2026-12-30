param([string]$Executable = (Join-Path $PSScriptRoot '../build/Release/fw3imgedit.exe'))
$ErrorActionPreference = 'Stop'
$Executable = (Resolve-Path $Executable).Path
$root = Join-Path ([IO.Path]::GetTempPath()) ('fw3-workflow-test-' + [guid]::NewGuid())
$inputDir = Join-Path $root 'input'
$outputDir = Join-Path $root 'output'
New-Item -ItemType Directory $inputDir | Out-Null
$recoveryDir = Join-Path $root 'recovery'
$formatsInput=Join-Path $root 'formats-input'
$formatsOutput=Join-Path $root 'formats-output'

function Run([string[]]$command) {
    $result = & $Executable @command
    if ($LASTEXITCODE) { throw "CLI failed ($command)" }
    $result | ConvertFrom-Json
}
function Assert($condition, [string]$message) {
    if (-not $condition) { throw $message }
}
function Pixel([string]$file, [int]$x, [int]$y, [string]$expected, [int]$layer=0) {
    $command = @('sample',$file,"$x","$y")
    if ($layer) { $command += @('0',"$layer") }
    $actual = (Run $command).argb
    Assert ($actual -eq $expected) "Pixel ($x,$y) was $actual. Expected $expected."
}

try {
    $showPath=Join-Path $root 'drawing test.fw3show'
    $showRecipe=Join-Path $root 'show.recipe'
    $showResult=Join-Path $root 'show.png'
    $keep=Join-Path $root 'keep-alpha.fw3edit'
    $null=Run @('new','128','50','00000000',$keep,'pencil:40FF0000:20,23;95,23',
        'select-rect:replace:40,0,51,50','keep-alpha:stroke:9,50,100,smooth:FF0000FF:1,23;120,23;1,23')
    Pixel $keep 38 23 '40FF0000'
    Pixel $keep 64 23 '40800080'
    Pixel $keep 64 22 '00000000'
    $null=Run @('new','128','50','800000FF',$keep,'keep-alpha:pencil:FFFF0000:1,2;126,2',
        'keep-alpha:stroke:13:FF77AAEE:5,30;124,30','keep-alpha:stroke:9:00112233:5,30;124,30')
    Pixel $keep 64 2 '80FF0000'
    Pixel $keep 64 30 '8077AAEE'
    $null=Run @('new','128','50','007744AA',$keep,'layer-add:empty','keep-alpha:pencil:112233:7,7')
    Pixel $keep 7 7 '00000000' 2
    @('keep-alpha:taper:60:stroke:13,100,100,ink:FF112233:12,24;116,24')|Set-Content $showRecipe -Encoding ascii
    $null=Run @('show-create','128','50','7F00FF00',$showPath,$showRecipe,'0')
    $null=Run @('export',$showPath,$showResult)
    Pixel $showResult 30 24 '7F112233'
    foreach($invalid in 'keep-alpha:fill:112233','keep-alpha:erase:4:1,1','keep-alpha:keep-alpha:pencil:FFEEAA:5,5') {
        & $Executable new 10 10 00000000 $keep $invalid 2>$null|Out-Null
        if(!$LASTEXITCODE){throw "Accepted invalid command $invalid"}
    }
    @('select-rect:replace:0,0,4,4','fill:FF00FF','select-clear','stroke:2,100,100,smooth:334455:6,1;6,6') | Set-Content $showRecipe -Encoding utf8
    $null=Run @('show-create','8','8','112233',$showPath,$showRecipe,'90')
    $meta=Run @('info',$showPath)
    Assert ($meta.frames -eq 2 -and $meta.commands -eq 4 -and $meta.intervalMs -eq 90) 'Drawing show metadata'
    $null=Run @('export',$showPath,$showResult)
    Pixel $showResult 1 1 'FFFF00FF'
    Pixel $showResult 1 6 'FF112233'
    @('camera:50,25,40,600','stroke:1024,100,100,smooth:FFFFFF:5,25,1;50,25,25;95,25,1','camera:fit,300') | Set-Content $showRecipe -Encoding utf8
    $null=Run @('show-create','100','50','000000',$showPath,$showRecipe,'30')
    Assert ((Run @('info',$showPath)).frames -eq 1) 'Camera moves counted as strokes'
    $null=Run @('export',$showPath,$showResult)
    Pixel $showResult 50 34 'FFFFFFFF'
    Pixel $showResult 6 34 'FF000000'
    Pixel $showResult 94 34 'FF000000'
    $null=Run @('new','100','100','000000',$showResult,'stroke:81,100,0,smooth:FFFFFF:50,50,81;80,50,3')
    Pixel $showResult 80 50 'FFFFFFFF'
    $null=Run @('new','1024','1024','FFFFFF',$showResult,'stroke:1024:123456:512,512;515,532')
    Pixel $showResult 220 220 'FF123456'
    $null=Run @('new','240','64','FFFFFF',$showResult,'taper:91:start-width:20:stroke:31,100,100,ink:000000:25,32;215,32')
    Pixel $showResult 25 32 'FF000000'
    Pixel $showResult 25 40 'FFFFFFFF'
    Pixel $showResult 90 40 'FF000000'
    Pixel $showResult 214 40 'FFFFFFFF'
    $null=Run @('new','100','64','FFFFFF',$showResult,'start-width:0:stroke:31:000000:25,32')
    Pixel $showResult 25 34 'FFFFFFFF'
    $null=Run @('new','100','64','FFFFFF',$showResult,'start-width:100:stroke:31:000000:25,32')
    Pixel $showResult 25 40 'FF000000'
    $null=Run @('new','200','64','FFFFFF',$showResult,'taper:80:stroke:21:000000:15,32;180,32')
    Pixel $showResult 30 40 'FF000000'
    Pixel $showResult 177 38 'FFFFFFFF'
    Pixel $showResult 177 32 'FF000000'
    $null=Run @('new','100','64','FFFFFF',$showResult,'taper:100:stroke:21:000000:15,32')
    Pixel $showResult 15 40 'FF000000'
    $null=Run @('new','100','64','FFFFFF',$showResult,'stroke:21,100,100,flat:000000:45,32')
    Pixel $showResult 51 28 'FF000000'
    Pixel $showResult 51 36 'FFFFFFFF'
    $null=Run @('new','100','64','FF0000',$showResult,'stroke:21,100,100,smooth,100,0:0000FF:20,32;80,32')
    Pixel $showResult 50 32 'FFFF0000'
    $null=Run @('new','100','64','FFFFFF',$showResult,'taper:91:stroke:23,100,100,ink,0,12:232832:10,32;90,32')
    Pixel $showResult 86 40 'FFFFFFFF'
    if((Run @('sample',$showResult,'15','32')).argb -eq 'FFFFFFFF'){throw 'Missing ink nib'}
    $null=Run @('new','100','64','FFFFFF',$showResult,'stroke:1,100,100,smooth:000000:10,10;50,50')
    if((Run @('sample',$showResult,'30','31')).argb -in 'FFFFFFFF','FF000000'){throw '1px diagonal lost coverage'}
    foreach($bad in @("FW3SHOW 2 8 8 FFFFFF 0`nfill:FFFFFF","FW3SHOW 1 8 8 FFFFFF 20`nlayer-import:x.png","FW3SHOW 1 8 8 FFFFFF -1`nfill:000000")) {
        [IO.File]::WriteAllText($showPath,$bad)
        & $Executable info $showPath 2>$null | Out-Null
        Assert ($LASTEXITCODE -ne 0) 'Malformed or external drawing show operation was accepted'
    }
    New-Item -ItemType Directory $recoveryDir | Out-Null
    $older=Join-Path $recoveryDir 'older.fw3edit'
    $usable=Join-Path $recoveryDir 'usable.fw3edit'
    $broken=Join-Path $recoveryDir 'broken.fw3edit'
    $live=Join-Path $recoveryDir "$PID-live.fw3edit"
    $recovered=Join-Path $root 'recovered.fw3edit'
    $null=Run @('new','25','16','FF110000',$older)
    $null=Run @('new','25','16','FF001100',$usable,'layer-add:Edit','stroke:1:FF002200:1,1')
    $null=Run @('new','25','16','FF000011',$live)
    [IO.File]::WriteAllBytes($broken,[byte[]]@(0,1,2,3))
    $date=[DateTime]::UtcNow
    [IO.File]::SetLastWriteTimeUtc($older,$date.AddMinutes(-3))
    [IO.File]::SetLastWriteTimeUtc($usable,$date.AddMinutes(-2))
    [IO.File]::SetLastWriteTimeUtc($broken,$date.AddMinutes(-1))
    [IO.File]::SetLastWriteTimeUtc($live,$date)
    $result=Run @('recover',$recoveryDir,$recovered)
    Assert ($result.source -eq $usable -and $result.layers -eq 2) 'Recovery missed the newest readable inactive project.'
    Pixel $recovered 1 1 'FF002200'
    Assert (Test-Path -LiteralPath $broken) 'Recovery removed the unreadable project.'
    $hash=(Get-FileHash $recovered).Hash
    & $Executable recover $recoveryDir $recovered 2>$null | Out-Null
    Assert ($LASTEXITCODE -ne 0 -and (Get-FileHash $recovered).Hash -eq $hash) 'Recovery overwrote an existing destination.'

    $photo=Join-Path $root 'camera.jpg'
    $reference=Join-Path $root 'orientation-reference.png'
    $actual=Join-Path $root 'orientation-actual.png'
    $null=Run @('new','9','7','FF314B65',$photo,
        'shape:rect-fill:pixel:1:FFFF0000:0,0,4,3','shape:rect-fill:pixel:1:FF00FF00:5,4,9,7')
    $jpegDefault=Join-Path $root 'default-quality.jpg'
    $jpegExplicit=Join-Path $root 'explicit-quality.jpg'
    $jpegCompact=Join-Path $root 'compact.jpg'
    $jpegHigh=Join-Path $root 'quality.jpeg'
    $null=Run @('edit',$photo,$jpegDefault)
    $null=Run @('extract',$photo,$jpegExplicit,'merged','--jpeg-quality','92')
    Assert ((Get-FileHash $jpegDefault).Hash -eq (Get-FileHash $jpegExplicit).Hash) 'Explicit quality 92 differs from the default.'
    $matteProject=Join-Path $root 'matte-source.fw3edit'
    $matteImage=Join-Path $root 'matte.jpg'
    $matteExpected=Join-Path $root 'matte-reference.jpg'
    $null=Run @('new','65','40','8060A0E0',$matteProject)
    $null=Run @('new','65','40','FF4172A3',$matteExpected,'--jpeg-quality','100')
    $null=Run @('edit',$matteProject,$matteImage,'--jpeg-background','224466','--jpeg-quality','100')
    $matteHash=(Get-FileHash $matteExpected).Hash
    Assert ((Get-FileHash $matteImage).Hash -eq $matteHash) 'JPEG did not composite partial alpha against the custom matte.'
    $null=Run @('extract',$matteProject,$matteImage,'merged','--jpeg-quality','100','--jpeg-background','#224466')
    Assert ((Get-FileHash $matteImage).Hash -eq $matteHash) 'Extract ignored the custom JPEG matte.'
    & $Executable edit $matteProject $matteImage --jpeg-background 80224466 2>$null | Out-Null
    Assert ($LASTEXITCODE -eq 2 -and (Get-FileHash $matteImage).Hash -eq $matteHash) 'Invalid JPEG matte modified the destination.'
    & $Executable edit $matteProject $actual --jpeg-background 000000 2>$null | Out-Null
    Assert ($LASTEXITCODE -eq 2 -and !(Test-Path -LiteralPath $actual)) 'Accepted JPEG matte for PNG output.'
    $null=Run @('edit',$photo,$jpegCompact,'--jpeg-quality','0')
    $null=Run @('edit',$photo,$jpegHigh,'--jpeg-quality','100')
    Assert ((Get-Item -LiteralPath $jpegCompact).Length -lt (Get-Item -LiteralPath $jpegHigh).Length) 'The JPEG encoder ignored quality.'
    $protectedJpeg=(Get-FileHash $jpegHigh).Hash
    & $Executable edit $photo $jpegHigh --jpeg-quality 101 2>$null | Out-Null
    Assert ($LASTEXITCODE -eq 2 -and (Get-FileHash $jpegHigh).Hash -eq $protectedJpeg) 'Invalid quality modified the destination.'
    & $Executable edit $photo $actual --jpeg-quality 50 2>$null | Out-Null
    Assert ($LASTEXITCODE -eq 2 -and !(Test-Path -LiteralPath $actual)) 'Accepted JPEG quality for PNG output.'
    $cameraBytes=[IO.File]::ReadAllBytes($photo)
    # Insert a little-endian Exif APP1 block while retaining the same JPEG data.
    [byte[]]$app1=0xff,0xe1,0,34,69,120,105,102,0,0,73,73,42,0,8,0,0,0,1,0,18,1,3,0,1,0,0,0,1,0,0,0,0,0,0,0
    $oriented=Join-Path $root 'oriented.jpg'
    $transforms=@(@(),@('flip-x'),@('rotate180'),@('flip-y'),@('rotate90','flip-x'),@('rotate90'),
                  @('rotate90','flip-y'),@('rotate90-ccw'))
    foreach($orientation in 1..9) {
        $app1[28]=[byte]$orientation
        [IO.File]::WriteAllBytes($oriented,[byte[]]($cameraBytes[0..1]+$app1+$cameraBytes[2..($cameraBytes.Length-1)]))
        $info=Run @('info',$oriented)
        $swapped=$orientation -ge 5 -and $orientation -le 8
        $width=if($swapped){7}else{9}
        $height=if($swapped){9}else{7}
        Assert ($info.width -eq $width -and $info.height -eq $height -and $info.frames -eq 1) "Orientation $orientation reported incorrect dimensions"
        $ops=$transforms[($orientation-1)%8]
        $null=Run (@('edit',$photo,$reference)+$ops)
        $null=Run @('edit',$oriented,$actual)
        Assert ((Get-FileHash $reference).Hash -eq (Get-FileHash $actual).Hash) "Incorrect JPEG orientation $orientation"
        foreach($point in @(@(1,2,0),@(0,1,2),@(($width-1),($height-1),1))){
            $expected=Run (@('sample',$reference)+$point)
            $picked=Run (@('sample',$oriented)+$point)
            Assert ($picked.argb -eq $expected.argb) "JPEG point or radius changed for orientation $orientation"
        }
    }
    $tiff=Join-Path $root 'camera.tiff'
    $null=Run @('edit',$photo,$tiff)
    $original=[IO.File]::ReadAllBytes($tiff)
    $ifd=[BitConverter]::ToInt32($original,4)
    $entries=[BitConverter]::ToUInt16($original,$ifd)
    $append=[Collections.Generic.List[byte]]::new()
    if($original.Length%2){$append.Add(0)}
    $offset=$original.Length+$append.Count
    $append.AddRange([BitConverter]::GetBytes([uint16]($entries+1)))
    # Splice Orientation between StripOffsets and SamplesPerPixel.
    $inserted=$false
    for($i=0;$i -lt $entries;$i++) {
        $start=$ifd+2+$i*12
        if(!$inserted -and [BitConverter]::ToUInt16($original,$start) -gt 274) {
            $append.AddRange([byte[]](18,1,3,0,1,0,0,0,6,0,0,0))
            $inserted=$true
        }
        $append.AddRange([byte[]]$original[$start..($start+11)])
    }
    Assert $inserted 'Could not insert the TIFF orientation fixture tag.'
    $append.AddRange([BitConverter]::GetBytes(0))
    $taggedTiff=Join-Path $root 'oriented.tiff'
    [BitConverter]::GetBytes([int]$offset).CopyTo($original,4)
    [IO.File]::WriteAllBytes($taggedTiff,[byte[]]($original+$append.ToArray()))
    $null=Run @('edit',$tiff,$reference,'rotate90')
    $null=Run @('edit',$taggedTiff,$actual)
    $info=Run @('info',$taggedTiff)
    Assert ($info.width -eq 7 -and $info.height -eq 9 -and
            (Get-FileHash $reference).Hash -eq (Get-FileHash $actual).Hash) 'Incorrect TIFF orientation'
    Assert ((Run @('sample',$taggedTiff,1,6,2)).argb -eq (Run @('sample',$reference,1,6,2)).argb) 'TIFF oriented sample changed'

    $scaled = Join-Path $root 'scaled.png'
    $null = Run @('new','2','1','000000FF',$scaled,'stroke:1:FFFF0000:0,0','resize:1x1:quality')
    Pixel $scaled 0 0 '80FF0000'

    $first = Join-Path $inputDir 'first.png'
    $second = Join-Path $inputDir 'second.png'
    $null = Run @('new','8','8','80101010',$first)
    $null = Run @('new','8','8','FF101010',$second)
    $beforeHash=(Get-FileHash $second).Hash
    $lock=[IO.File]::Open($second,[IO.FileMode]::Open,[IO.FileAccess]::Read,[IO.FileShare]::Read)
    try {
        & $Executable edit $first $second invert 2>$null | Out-Null
        Assert ($LASTEXITCODE -ne 0) 'Save unexpectedly replaced a locked destination.'
    } finally { $lock.Dispose() }
    Assert ((Get-FileHash $second).Hash -eq $beforeHash) 'Failed replacement altered the original file.'
    Assert (!(Get-ChildItem -LiteralPath $inputDir -Force -Filter '.fw3-save-*.tmp')) 'Failed replacement left a temporary file.'
    $result = Join-Path $root 'adjusted.png'
    $neutral = Join-Path $root 'neutral.png'
    $null = Run @('edit',$first,$neutral,'select-ellipse:replace:1,1,6,6','adjust:0,0,0,0,0,255')
    Assert ((Get-FileHash $first).Hash -eq (Get-FileHash $neutral).Hash) 'Neutral adjustment changed the image.'
    $identity=Join-Path $root 'identity.fw3edit'
    $sameSize=Join-Path $root 'same-size.fw3edit'
    $null=Run @('new','24','20','00000000',$identity,'stroke:1:FFAABBCC:5,5',
        'vector-add:shape:rect-fill:aa:1:8000FF44:10,5,19,15','mask-set','layer-select:1')
    $null=Run @('edit',$identity,$sameSize,'resize:24x20:quality','canvas:24x20:bottom-right')
    Assert ((Get-FileHash $identity).Hash -eq (Get-FileHash $sameSize).Hash) 'Same-size operations changed the layered project.'
    $null=Run @('new','8','6','FF123456',$neutral,'select-rect:replace:1,1,2,2',
        'resize:8x6:quality','canvas:8x6:center','clear-pixels')
    Pixel $neutral 1 1 '00000000'
    Pixel $neutral 0 0 'FF123456'
    $poster=Join-Path $root 'poster.png'
    $null=Run @('new','8','6','806040DC',$poster,'select-rect:replace:2,1,3,3','posterize:3')
    Pixel $poster 2 1 '808080FF'
    Pixel $poster 1 1 '806040DC'
    $null=Run @('edit',$poster,$neutral,'posterize:256')
    Assert ((Get-FileHash $poster).Hash -eq (Get-FileHash $neutral).Hash) '256-level posterize was not an identity.'
    $binaryTone=Join-Path $root 'threshold.png'
    $null=Run @('new','8','6','80404040',$binaryTone,'stroke:1:80808080:3,2','stroke:1:80FF0000:2,2',
        'stroke:1:8000FF00:4,2','select-rect:replace:2,1,3,3','threshold:54,128')
    Pixel $binaryTone 1 2 '80404040'
    Pixel $binaryTone 2 2 '80FFFFFF'
    Pixel $binaryTone 3 2 '80FFFFFF'
    Pixel $binaryTone 4 2 '80000000'
    $null=Run @('edit',$binaryTone,$neutral,'threshold:128')
    Pixel $neutral 1 2 '80000000'
    Pixel $neutral 2 2 '80FFFFFF'

    $vignette=Join-Path $root 'vignette.fw3edit'
    $vignetteBase=Join-Path $root 'vignette-base.fw3edit'
    $null=Run @('new','9','9','80FFFFFF',$vignetteBase)
    $null=Run @('edit',$vignetteBase,$vignette,'vignette:50,50,50,100')
    Pixel $vignette 4 4 '80FFFFFF' 1
    Pixel $vignette 7 4 '80808080' 1
    Pixel $vignette 8 4 '80000000' 1
    $null=Run @('edit',$vignetteBase,$vignette,'select-rect:replace:0,0,4,9','select-rect:subtract:0,0,1,1',
        'vignette:0,50,50,100')
    Pixel $vignette 0 4 '80FFFFFF' 1
    Pixel $vignette 0 0 '80FFFFFF' 1
    Pixel $vignette 1 0 '80000000' 1
    Pixel $vignette 8 4 '80FFFFFF' 1
    $null=Run @('edit',$vignetteBase,$vignette,'vignette:0,50,50,0')
    Assert ((Get-FileHash $vignetteBase).Hash -eq (Get-FileHash $vignette).Hash) 'Zero-strength vignette changed pixels.'

    $keyed=Join-Path $root 'keyed.fw3edit'
    $null=Run @('new','4','4','FFFFFFFF',$keyed,'select-rect:replace:1,1,2,2','color-to-alpha:FFFFFF')
    Pixel $keyed 1 1 '00000000' 1
    Pixel $keyed 0 0 'FFFFFFFF' 1
    $null=Run @('new','4','4','FF808080',$keyed,'color-to-alpha:FFFFFF,50')
    Pixel $keyed 1 1 'BF555555' 1
    $null=Run @('new','4','4','80808080',$keyed,'color-to-alpha:FFFFFF')
    Pixel $keyed 1 1 '40000000' 1
    $null=Run @('new','4','4','FF000000',$keyed,'color-to-alpha:FFFFFF')
    Pixel $keyed 1 1 'FF000000' 1
    $null=Run @('new','4','4','FFFEFFFF',$keyed,'color-to-alpha:FFFFFF')
    Pixel $keyed 1 1 '0100FFFF' 1
    $null=Run @('new','4','4','FF408060',$keyed,'color-to-alpha:008040')
    Pixel $keyed 1 1 '40FF80C0' 1
    $neutralKey=Join-Path $root 'neutral-key.fw3edit'
    $null=Run @('edit',$keyed,$neutralKey,'color-to-alpha:FF80C0,0')
    Assert ((Get-FileHash $keyed).Hash -eq (Get-FileHash $neutralKey).Hash) 'Zero-strength color to alpha changed pixels.'

    $sepia=Join-Path $root 'sepia.fw3edit'
    $null=Run @('new','8','6','80145AA0',$sepia,'select-rect:replace:2,1,3,3','sepia:50')
    Pixel $sepia 2 2 '80405D75' 1
    Pixel $sepia 0 0 '80145AA0' 1
    $sepiaIdentity=Join-Path $root 'sepia-identity.fw3edit'
    $null=Run @('edit',$sepia,$sepiaIdentity,'sepia:0')
    Pixel $sepiaIdentity 2 2 '80405D75' 1
    Pixel $sepiaIdentity 0 0 '80145AA0' 1
    $null=Run @('edit',$sepia,$sepiaIdentity,'select-rect:replace:0,0,1,1','sepia:100','sepia:0','repeat-effect')
    Pixel $sepiaIdentity 0 0 '8082745A' 1
    Pixel $sepiaIdentity 2 2 '80405D75' 1
    & $Executable edit $sepia $sepiaIdentity 'sepia:101' 2>$null | Out-Null
    Assert ($LASTEXITCODE -eq 2) 'Sepia accepted an intensity above 100%.'
    $balance=Join-Path $root 'white-balance.fw3edit'
    $null=Run @('new','8','8','80808080',$balance,'select-ellipse:replace:1,1,6,6','white-balance:100,-100')
    Pixel $balance 4 4 '808D8F69' 1
    Pixel $balance 1 1 '80808080' 1
    $balanceNext=Join-Path $root 'white-balance-repeat.fw3edit'
    $null=Run @('edit',$balance,$balanceNext,'white-balance:0,0')
    Assert ((Get-FileHash $balance).Hash -eq (Get-FileHash $balanceNext).Hash) 'Neutral white balance changed the image.'
    $null=Run @('edit',$balance,$balanceNext,'select-rect:replace:0,0,1,1','white-balance:-100,0',
        'white-balance:0,0','repeat-effect')
    Pixel $balanceNext 0 0 '806080AA' 1
    Pixel $balanceNext 4 4 '808D8F69' 1
    foreach($invalid in 'white-balance:101,0','white-balance:0,-101','white-balance:30'){
        & $Executable edit $balance $balanceNext $invalid 2>$null | Out-Null
        Assert ($LASTEXITCODE -eq 2) "White balance accepted $invalid."
    }
    $exposure=Join-Path $root 'exposure.fw3edit'
    $null=Run @('new','8','8','808055F0',$exposure,'select-ellipse:replace:1,1,6,6','exposure:+1.0')
    Pixel $exposure 4 4 '80B076FF' 1
    Pixel $exposure 1 1 '808055F0' 1
    $exposureNext=Join-Path $root 'exposure-next.fw3edit'
    $null=Run @('edit',$exposure,$exposureNext,'exposure:0.0')
    Assert ((Get-FileHash $exposure).Hash -eq (Get-FileHash $exposureNext).Hash) 'Zero EV changed the image.'
    $null=Run @('edit',$exposure,$exposureNext,'select-rect:replace:0,0,1,1','exposure:-1,0','exposure:0','repeat-effect')
    Pixel $exposureNext 0 0 '80412980' 1
    Pixel $exposureNext 4 4 '80B076FF' 1
    foreach($invalid in 'exposure:4.1','exposure:-4.1','exposure:0.25'){
        & $Executable edit $exposure $exposureNext $invalid 2>$null | Out-Null
        Assert ($LASTEXITCODE -eq 2) "Exposure accepted $invalid."
    }
    $auto=Join-Path $root 'auto-level.fw3edit'
    $null=Run @('new','24','12','80606060',$auto,'stroke:1:FF303030:6,5','stroke:1:FF909090:10,5',
        'stroke:1:FFFFFFFF:0,0','select-ellipse:replace:3,2,12,8','auto-level')
    Pixel $auto 6 5 'FF000000' 1
    Pixel $auto 8 5 '80808080' 1
    Pixel $auto 10 5 'FFFFFFFF' 1
    Pixel $auto 3 2 '80606060' 1
    Pixel $auto 0 0 'FFFFFFFF' 1
    $autoNext=Join-Path $root 'auto-level-next.fw3edit'
    $null=Run @('new','12','12','00000000',$auto,'stroke:1:02303030:1,1','stroke:1:FF606060:2,2',
        'stroke:1:FF909090:3,3','auto-level')
    Pixel $auto 2 2 'FF000000' 1
    Pixel $auto 3 3 'FFFFFFFF' 1
    $null=Run @('new','12','12','80404040',$auto)
    $null=Run @('edit',$auto,$autoNext,'auto-level')
    Assert ((Get-FileHash $auto).Hash -eq (Get-FileHash $autoNext).Hash) 'Auto-level changed a flat layer.'
    $tones=Join-Path $root 'tones.fw3edit'
    $null=Run @('new','8','8','80404040',$tones,'stroke:1:FFC0C0C0:3,3',
        'stroke:1:FF808080:4,3','select-ellipse:replace:1,1,6,6','shadows-highlights:100,-100')
    Pixel $tones 2 3 '805C5C5C' 1
    Pixel $tones 3 3 'FFA3A3A3' 1
    Pixel $tones 4 3 'FF808080' 1
    Pixel $tones 1 1 '80404040' 1
    $tonesNext=Join-Path $root 'tones-next.fw3edit'
    $null=Run @('edit',$tones,$tonesNext,'shadows-highlights:0,0')
    Assert ((Get-FileHash $tones).Hash -eq (Get-FileHash $tonesNext).Hash) 'Neutral shadows/highlights changed the layer.'
    $null=Run @('new','4','4','80404040',$tonesNext,'shadows-highlights:-100,100')
    Pixel $tonesNext 0 0 '80363636' 1
    foreach($invalid in 'shadows-highlights:101,0','shadows-highlights:0,-101','shadows-highlights:25'){
        & $Executable edit $tones $tonesNext $invalid 2>$null | Out-Null
        Assert ($LASTEXITCODE -eq 2) "Shadows/highlights accepted $invalid."
    }
    $alpha=Join-Path $root 'inverted-alpha.fw3edit'
    $null=Run @('new','8','8','00000000',$alpha,'stroke:1:804080C0:3,3','stroke:1:FFAABBCC:4,3',
        'select-ellipse:replace:1,1,6,6','invert-alpha')
    Pixel $alpha 2 3 'FF000000' 1
    Pixel $alpha 3 3 '7F4080C0' 1
    Pixel $alpha 1 1 '00000000' 1
    $alphaNext=Join-Path $root 'restored-alpha.fw3edit'
    $null=Run @('edit',$alpha,$alphaNext,'select-ellipse:replace:1,1,6,6','invert-alpha')
    Pixel $alphaNext 4 3 'FFAABBCC' 1
    Pixel $alphaNext 3 3 '804080C0' 1
    Pixel $alphaNext 2 3 '00000000' 1
    $null=Run @('new','4','4','00000000',$alpha,'invert-alpha')
    Pixel $alpha 0 0 'FF000000' 1
    $null=Run @('new','4','4','FFFFFFFF',$alpha,'invert-alpha','layer-add:Empty','repeat-effect')
    Pixel $alpha 1 1 'FF000000' 2
    $effects=Join-Path $root 'repeat-effect.fw3edit'
    $repeatRecipe=Join-Path $root 'repeat-effect.txt'
    Set-Content -LiteralPath $repeatRecipe -Encoding utf8 -Value @('layer-select:1',
        'select-rect:replace:1,1,2,2','posterize:256','repeat-effect')
    $null=Run @('new','8','6','FF2299CC',$effects,'layer-add:Top','fill:FF6040DC',
        'posterize:3','--recipe',$repeatRecipe)
    Pixel $effects 1 1 'FF0080FF' 1
    Pixel $effects 0 0 'FF2299CC' 1
    Pixel $effects 0 0 'FF8080FF' 2
    & $Executable edit $effects $effects 'repeat-effect' 2>$null | Out-Null
    Assert ($LASTEXITCODE -eq 2) 'Repeat-effect unexpectedly used state from a previous invocation.'
    $mosaic=Join-Path $root 'mosaic.png'
    $dot=@('stroke:1:FFFF0000:0,0','stroke:1:800000FF:1,0')
    $null=Run (@('new','5','3','00000000',$mosaic)+$dot+@('pixelate:2'))
    Pixel $mosaic 0 0 '60AA0055'
    Pixel $mosaic 1 1 '60AA0055'
    Pixel $mosaic 2 0 '00000000'
    $null=Run (@('new','5','3','00000000',$mosaic)+$dot+
        @('select-rect:replace:0,0,2,2','select-rect:subtract:1,0,1,1','pixelate:2'))
    Pixel $mosaic 0 0 '55FF0000'
    Pixel $mosaic 0 1 '55FF0000'
    Pixel $mosaic 1 0 '800000FF'
    Pixel $mosaic 2 0 '00000000'
    $rotation=Join-Path $root 'rotation.fw3edit'
    $rotated=Join-Path $root 'rotated.fw3edit'
    $rotatedImage=Join-Path $root 'rotated.png'
    $rotationReference=Join-Path $root 'rotation-reference.png'
    $null=Run @('new','12','8','00000000',$rotation,'stroke:1:FFAABBCC:2,3',
        'vector-add:shape:rect-fill:pixel:1:8000FF44:6,1,11,5',
        'select-rect:replace:7,2,2,2','mask-set')
    $null=Run @('edit',$rotation,$rotated,'rotate90-ccw')
    $size=Run @('info',$rotated)
    Assert ($size.width -eq 8 -and $size.height -eq 12) 'Counterclockwise rotation did not swap dimensions.'
    Assert ((Run @('layers',$rotated)).layers[1].object -match 'shape:') 'Rotation discarded the editable vector.'
    Pixel $rotated 3 9 'FFAABBCC'
    Pixel $rotated 2 4 '8000FF44'
    Pixel $rotated 1 4 '00000000'
    $null=Run @('edit',$rotated,$rotatedImage,'rotate90')
    $null=Run @('edit',$rotation,$rotationReference)
    Assert ((Get-FileHash $rotatedImage).Hash -eq (Get-FileHash $rotationReference).Hash) 'Opposite rotations did not restore the composite.'
    $null=Run @('edit',$rotation,$rotatedImage,'rotate180')
    $null=Run @('edit',$rotation,$rotationReference,'flip-x','flip-y')
    Assert ((Get-FileHash $rotatedImage).Hash -eq (Get-FileHash $rotationReference).Hash) '180-degree rotation differs from both flips.'
    $null=Run @('new','67','69','00010203',$rotation,
        'stroke:1:FF112233:3,2','stroke:1:80778899:66,68','stroke:1:FFAABBCC:64,63')
    $null=Run @('edit',$rotation,$rotated,'rotate90-ccw')
    Pixel $rotated 2 63 'FF112233' 1
    Pixel $rotated 68 0 '80778899' 1
    Pixel $rotated 63 2 'FFAABBCC' 1
    Pixel $rotated 0 0 '00010203' 1
    $null=Run @('edit',$rotated,$rotated,'rotate90')
    Assert ((Get-FileHash $rotated).Hash -eq (Get-FileHash $rotation).Hash) 'Tiled rotation did not restore partial blocks.'

    $null=Run @('edit',$rotation,$rotated,'rotate:0.0:expand:quality')
    Assert ((Get-FileHash $rotated).Hash -eq (Get-FileHash $rotation).Hash) 'Zero rotation changed the document.'
    $null=Run @('edit',$rotation,$rotated,'rotate:-90:expand:quality')
    Pixel $rotated 2 63 'FF112233' 1
    Pixel $rotated 0 0 '00010203' 1
    $null=Run @('new','9','9','00000000',$rotatedImage,'shape:rect-fill:pixel:1:FFFF0000:6,3,8,5','rotate:45:clip:nearest')
    Pixel $rotatedImage 6 6 'FFFF0000'
    Pixel $rotatedImage 6 2 '00000000'
    $size=Run @('info',$rotatedImage)
    Assert ($size.width -eq 9 -and $size.height -eq 9) 'Clipped rotation changed the canvas size.'
    $null=Run @('new','1','1','FFFF0000',$rotatedImage,'rotate:45.0:expand:quality')
    $size=Run @('info',$rotatedImage)
    Assert ($size.width -eq 2 -and $size.height -eq 2) 'Expanded rotation did not cover the source.'
    Pixel $rotatedImage 0 0 '4BFF0000'
    $null=Run @('new','12','8','00000000',$rotated,
        'vector-add:shape:rect-fill:pixel:1:8000FF44:6,1,11,5',
        'select-rect:replace:7,2,2,2','mask-set','rotate:45:expand:nearest')
    $layer=(Run @('layers',$rotated)).layers[1]
    Assert ($layer.mask -and $layer.object -match '^matrix:.*:shape:') 'Angle rotation lost the vector or its mask.'
    Pixel $rotated 9 7 '8000FF44'
    Pixel $rotated 11 7 '00000000'
    & $Executable edit $rotated $rotated 'rotate:180.1' 2>$null | Out-Null
    Assert ($LASTEXITCODE -eq 2) 'Rotation accepted an angle above 180 degrees.'
    $null = Run @('edit',$first,$result,'select-rect:replace:1,2,3,3','adjust:20,0,0,0,0,255')
    Pixel $result 1 2 '80434343'
    Pixel $result 0 0 '80101010'
    $null = Run @('edit',$first,$result,'select-ellipse:replace:1,1,6,6','adjust:20,0,0,0,0,255')
    Pixel $result 4 4 '80434343'
    Pixel $result 1 1 '80101010'

    $filtered = Join-Path $root 'filter.fw3edit'
    $null = Run @('new','9','9','000000FF',$filtered,'stroke:1:FFFF0000:4,4','blur:1')
    Pixel $filtered 4 4 '40FF0000'
    Pixel $filtered 5 4 '20FF0000'
    Pixel $filtered 5 5 '10FF0000'
    Pixel $filtered 6 4 '00000000'
    $null = Run @('new','265','263','FF000000',$filtered,'stroke:1:FFFFFFFF:127,127','blur:1')
    Pixel $filtered 127 127 'FF404040'
    Pixel $filtered 128 127 'FF202020'
    Pixel $filtered 127 128 'FF202020'
    Pixel $filtered 128 128 'FF101010'
    $null = Run @('new','3','2','7F4080C0',$filtered,'blur:64')
    Pixel $filtered 0 0 '7F4080C0'
    Pixel $filtered 2 1 '7F4080C0'
    $null = Run @('new','6','1','FF808080',$filtered,'stroke:1:FF404040:1,0',
        'select-rect:replace:1,0,2,1','sharpen:1,100')
    Pixel $filtered 0 0 'FF808080'
    Pixel $filtered 1 0 'FF202020'
    Pixel $filtered 2 0 'FF909090'
    $null = Run @('new','140','140','00000000',$filtered,'stroke:1:01FF0000:70,70','sharpen:64,200')
    Pixel $filtered 70 70 '01FF0000'
    $null = Run @('new','9','9','FF000000',$filtered,'stroke:1:FFFFFFFF:4,4',
        'select-ellipse:replace:4,2,4,5','blur:1','fill:FFFF0000')
    Pixel $filtered 4 4 'FFFF0000'
    Pixel $filtered 3 4 'FF000000'

    $project = Join-Path $root 'mask.fw3edit'
    $untouched = Join-Path $root 'removed.fw3edit'
    $invert = Join-Path $root 'inverted.fw3edit'
    $null = Run @('new','12','12','FF101010',$project,'layer-add:Top',
        'stroke:20:FF00FF00:5,5','select-rect:replace:2,2,3,3','mask-set','select-clear','mask-erase:1:3,3')
    Assert ((Run @('layers',$project)).layers[1].mask) 'Mask did not survive project round-trip.'
    Pixel $project 2 2 'FF00FF00'
    Pixel $project 3 3 'FF101010'
    Pixel $project 7 7 'FF101010'
    Pixel $project 7 7 'FF00FF00' 2
    $null = Run @('edit',$project,$untouched,'mask-remove')
    Pixel $untouched 7 7 'FF00FF00'
    $null = Run @('edit',$project,$invert,'mask-invert')
    Pixel $invert 7 7 'FF00FF00'
    Pixel $invert 2 2 'FF101010'

    $applied=Join-Path $root 'applied.fw3edit'
    $maskedPng=Join-Path $root 'masked.png'
    $appliedPng=Join-Path $root 'applied.png'
    $partial=Join-Path $root 'partial.fw3edit'
    $null = Run @('new','17','9','FF181818',$partial,'layer-add:Partial','fill:80FF6040',
        'select-rect:replace:3,2,2,2','mask-set','select-clear','mask-stroke:1:80FFFFFF:5,2',
        'layer-mode:screen','layer-opacity:74')
    $null = Run @('edit',$partial,$maskedPng)
    $null = Run @('edit',$partial,$applied,'mask-apply')
    $null = Run @('edit',$applied,$appliedPng)
    Assert (!(Run @('layers',$applied)).layers[1].mask) 'The raster mask was not removed after applying'
    Pixel $applied 5 2 '40FF6040' 2
    Pixel $applied 6 2 '00000000' 2
    Assert ((Get-FileHash $maskedPng).Hash -eq (Get-FileHash $appliedPng).Hash) 'Applying the mask changed the composite'

    $uniform=Join-Path $root 'uniform.fw3edit'
    $badMask=Join-Path $root 'bad-mask.fw3edit'
    $null = Run @('new','513','513','FF807060',$uniform,'mask-set','mask-invert')
    Pixel $uniform 0 0 '00000000'
    Pixel $uniform 512 512 '00000000'
    $bytes=[IO.File]::ReadAllBytes($uniform)
    $firstBlock=32+2*[BitConverter]::ToUInt32($bytes,24)
    Assert ([BitConverter]::ToUInt32($bytes,$firstBlock) -eq 0x40000000) 'Uniform mask block was not serialized'
    $bytes[$firstBlock+1]=1
    [IO.File]::WriteAllBytes($badMask,$bytes)
    & $Executable info $badMask 2>$null | Out-Null
    Assert ($LASTEXITCODE -ne 0) 'A malformed uniform mask block was accepted'

    $solid=Join-Path $root 'solid-raster.fw3edit'
    $badRaster=Join-Path $root 'bad-raster.fw3edit'
    $null=Run @('new','513','513','00000000',$solid,'select-rect:replace:5,3,317,401','fill:80A15522')
    Pixel $solid 5 3 '80A15522' 1
    Pixel $solid 321 403 '80A15522' 1
    Pixel $solid 4 3 '00000000' 1
    Pixel $solid 322 403 '00000000' 1
    $bytes=[IO.File]::ReadAllBytes($solid)
    $firstBlock=48+2*[BitConverter]::ToUInt32($bytes,24)
    Assert ([BitConverter]::ToUInt32($bytes,$firstBlock) -eq 0x40000000) 'Uniform raster block was not serialized'
    [IO.File]::WriteAllBytes($badRaster,$bytes[0..($bytes.Length-2)])
    & $Executable info $badRaster 2>$null | Out-Null
    Assert ($LASTEXITCODE -ne 0) 'A truncated uniform raster block was accepted'

    $packedRaster=Join-Path $root 'packed-raster.fw3edit'
    $null=Run @('new','128','128','FF505050',$packedRaster,
        'shape:rect-fill:pixel:1:FFB0B0B0:0,0,64,128')
    $bytes=[IO.File]::ReadAllBytes($packedRaster)
    $firstBlock=48+2*[BitConverter]::ToUInt32($bytes,24)
    $length=[BitConverter]::ToUInt32($bytes,$firstBlock)
    Assert ($length -gt 0 -and $length -lt 65536) 'Test raster was not compressed'
    [Array]::Clear($bytes,[int]($firstBlock+4),[int]$length)
    [IO.File]::WriteAllBytes($badRaster,$bytes)
    foreach($command in 'info','layers') {
        & $Executable $command $badRaster 2>$null | Out-Null
        Assert ($LASTEXITCODE -ne 0) "$command accepted an invalid compressed payload"
    }

    $vector = Join-Path $root 'vector.fw3edit'
    $null = Run @('new','16','12','FF101010',$vector,'vector-add:shape:rect-fill:aa:1:FFFF0000:1,1,8,8',
        'select-rect:replace:2,2,2,2','mask-set','vector-transform:1,0,0,1,4,0')
    Pixel $vector 6 2 'FFFF0000'
    Pixel $vector 2 2 'FF101010'
    & $Executable edit $vector $applied 'mask-apply' 2>$null | Out-Null
    Assert ($LASTEXITCODE -ne 0) 'Applying a mask silently rasterized a vector'

    $canvas = Join-Path $root 'canvas.fw3edit'
    $null = Run @('edit',$vector,$canvas,'canvas:20x16:bottom-right')
    $size = Run @('info',$canvas)
    Assert ($size.width -eq 20 -and $size.height -eq 16) 'Canvas dimensions did not update.'
    Assert ((Run @('layers',$canvas)).layers[1].object -match '^matrix:1,0,0,1,8,4:') 'Canvas anchor changed vector scale or lost the vector.'
    Pixel $canvas 10 6 'FFFF0000'
    Pixel $canvas 0 0 '00000000'
    $null = Run @('edit',$canvas,$canvas,'canvas:16x12:bottom-right')
    Pixel $canvas 6 2 'FFFF0000'
    $null = Run @('edit',$project,$canvas,'canvas:8x8:bottom-right')
    $rawCanvas=Join-Path $root 'raw-canvas.fw3edit'
    $null=Run @('new','5','4','00010203',$rawCanvas,'canvas:7x6:bottom-right')
    Pixel $rawCanvas 2 2 '00010203' 1
    Pixel $rawCanvas 1 1 '00000000' 1
    Pixel $canvas 0 0 'FF00FF00'
    Pixel $canvas 3 3 'FF101010'
    $null = Run @('edit',$project,$canvas,'layer-merge-down')
    Assert ((Run @('layers',$canvas)).layers.Count -eq 1) 'Masked merge did not collapse both layers.'
    Pixel $canvas 2 2 'FF00FF00'
    Pixel $canvas 3 3 'FF101010'
    Pixel $canvas 7 7 'FF101010'

    $pasted = Join-Path $root 'pasted.fw3edit'
    $extracted = Join-Path $root 'extracted.png'
    $null = Run @('edit',$project,$pasted,"paste-file:new:7,5:$scaled")
    Assert ((Run @('layers',$pasted)).layers.Count -eq 3) 'Paste did not create a layer.'
    $null = Run @('extract',$pasted,$extracted,'active','select-rect:replace:7,5,1,1')
    Pixel $extracted 0 0 '80FF0000'

    $tile=Join-Path $root 'paste-tile.png'
    $clipped=Join-Path $root 'paste-clipped.fw3edit'
    $null=Run @('new','3','3','00000000',$tile,'stroke:1:70445566:1,1','stroke:1:FF778899:2,2')
    $null=Run @('new','4','4','FF113355',$clipped,"paste-file:active:-1,-1:$tile")
    Pixel $clipped 0 0 '70445566'
    Pixel $clipped 1 1 'FF778899'
    Pixel $clipped 1 0 '00000000'
    Pixel $clipped 2 0 'FF113355'
    $null=Run @('new','12','12','00000000',$clipped,'stroke:1:FF112233:1,1',
        'stroke:1:80445566:4,3','stroke:1:FF778899:8,7','erase:1:1,1',
        'select-rect:replace:8,7,1,1','mask-set','layer-opacity:0','layer-visible:0')
    $selectionSize=Run @('extract',$clipped,$extracted,'active','select-layer-bounds')
    Assert ($selectionSize.width -eq 5 -and $selectionSize.height -eq 5) 'Layer bounds used stale extents or effective opacity.'
    $null=Run @('new','12','12','00000000',$clipped,"paste-file:object:7,6:$tile")
    $selectionSize=Run @('extract',$clipped,$extracted,'active','select-layer-bounds')
    Assert ($selectionSize.width -eq 3 -and $selectionSize.height -eq 3) 'Bitmap object bounds did not follow its placement.'
    Pixel $extracted 1 1 '70445566'
    $null=Run @('new','3','3','FF113355',$clipped,"paste-file:new:0,0:$tile")
    Assert ((Run @('layers',$clipped)).layers.Count -eq 2) 'Canvas-sized paste did not add a layer.'
    $null=Run @('extract',$clipped,$extracted,'active')
    Assert ((Get-FileHash $tile).Hash -eq (Get-FileHash $extracted).Hash) 'Canvas-sized paste changed the source pixels.'
    $tileProject=Join-Path $root 'paste-tile.fw3edit'
    $null=Run @('edit',$tile,$tileProject)
    $null=Run @('new','3','3','FF113355',$clipped,"paste-file:new:0,0:$tileProject")
    $null=Run @('extract',$clipped,$extracted,'active')
    Assert ((Get-FileHash $tile).Hash -eq (Get-FileHash $extracted).Hash) 'Project paste asset changed the original BGRA.'
    $null=Run @('edit',$project,$extracted)
    $referencePaste=Join-Path $root 'reference-paste.fw3edit'
    $null=Run @('new','20','20','00000000',$referencePaste,"paste-file:object:1,1:$extracted")
    $null=Run @('new','20','20','00000000',$clipped,"paste-file:object:1,1:$project")
    Assert ((Get-FileHash $referencePaste).Hash -eq (Get-FileHash $clipped).Hash) 'Project object paste did not use the visible composite.'

    $null=Run @('new','12','12','FF113355',$clipped,'stroke:3:FFB64D22:4,4',
        'select-all','select-clear',"paste-file:new:3,3:$tile",'pixels-transform:1,0,0,1,4,4')
    Pixel $clipped 4 4 'FFB64D22'
    Pixel $clipped 3 4 'FFB64D22'
    Pixel $clipped 5 5 'FFB64D22'
    Pixel $clipped 9 9 'FF778899'
    Pixel $clipped 9 9 'FF113355' 1

    $extractSource = Join-Path $root 'extract-source.fw3edit'
    $extractFlat = Join-Path $root 'extract-flat.png'
    $extractReference = Join-Path $root 'extract-reference.png'
    $rect = 'select-rect:replace:3,2,8,7'
    $hole = 'select-ellipse:subtract:5,4,4,3'
    $reselected = Join-Path $root 'reselected.fw3edit'
    $null = Run @('new','16','13','FF193F65',$reselected,$rect,$hole,'select-clear','select-clear',
        'stroke:1:FF445566:0,0','select-reselect','fill:FFEE4444')
    Pixel $reselected 0 0 'FF445566'
    Pixel $reselected 3 4 'FFEE4444'
    Pixel $reselected 6 5 'FF193F65'
    Pixel $reselected 11 4 'FF193F65'
    $null = Run @('edit',$reselected,$reselected,$rect,'select-clear','rotate90','select-reselect','fill:FF00FF00')
    Pixel $reselected 0 0 'FF00FF00'
    Pixel $reselected 12 15 'FF00FF00'
    $null = Run @('new','16','13','FF193F65',$extractSource,'layer-add:Masked','fill:80EE4444',
        'select-rect:replace:4,1,6,10','mask-set','layer-mode:screen','layer-opacity:50','layer-visible:0')
    $size = Run @('extract',$extractSource,$extracted,'active',$rect,$hole)
    Assert ($size.width -eq 8 -and $size.height -eq 7) 'Cropped selection dimensions changed.'
    Assert ($null -eq $size.PSObject.Properties['x'] -and $null -eq $size.PSObject.Properties['y']) 'Extract changed the default JSON shape.'
    Pixel $extracted 1 2 '80EE4444'
    Pixel $extracted 0 2 '00000000'
    Pixel $extracted 3 3 '00000000'
    $placement=Run @('extract',$extractSource,$extracted,'active','--origin',$rect,$hole)
    Assert ($placement.x -eq 3 -and $placement.y -eq 2 -and $placement.width -eq 8 -and $placement.height -eq 7) 'Extract did not report its canvas origin.'
    $restored=Join-Path $root 'restored-position.fw3edit'
    $null=Run @('new','16','13','FF101010',$restored,"paste-file:new:$($placement.x),$($placement.y):$extracted")
    Assert ((Run @('sample',$restored,'4','4','0','2')).argb -eq '80EE4444') 'Paste did not put the copied pixel at its old coordinate.'
    Assert ((Run @('sample',$restored,'6','5','0','2')).argb -eq '00000000') 'Paste filled the selection hole.'
    Assert ((Run @('sample',$restored,'4','4','0','1')).argb -eq 'FF101010') 'Paste altered the existing raster.'
    foreach($mode in 'merged','mask') {
        $placement=Run @('extract',$extractSource,$extractReference,$mode,$rect,'--origin')
        Assert ($placement.x -eq 3 -and $placement.y -eq 2) 'Buffered extraction returned output coordinates instead of canvas coordinates.'
    }
    $null = Run @('extract',$extractSource,$extracted,'active','select-rect:replace:2,1,11,8')
    Pixel $extracted 1 2 '00000000'
    Pixel $extracted 2 2 '80EE4444'
    Pixel $extracted 7 2 '80EE4444'
    Pixel $extracted 8 2 '00000000'
    $densitySource=Join-Path $root 'extract-density.fw3edit'
    $null = Run @('edit',$extractSource,$densitySource,'mask-properties:50,1')
    $null = Run @('extract',$densitySource,$extracted,'active','select-rect:replace:2,1,11,8')
    Pixel $extracted 1 2 '40EE4444'
    Pixel $extracted 7 2 '80EE4444'
    $scanSource=Join-Path $root 'scanline-source.fw3edit'
    $null=Run @('new','171','194','8000A040',$scanSource,
        'select-rect:replace:0,70,171,124','mask-set','mask-properties:50,1')
    $crop='select-ellipse:replace:11,17,143,161'
    foreach($extension in 'png','bmp','tiff') {
        $scanOutput=Join-Path $root "scanlines.$extension"
        $scanSize=Run @('extract',$scanSource,$scanOutput,'active',$crop)
        Assert ($scanSize.width -eq 143 -and $scanSize.height -eq 161) 'Streamed selection size changed'
        Pixel $scanOutput 0 0 '00000000'
        Pixel $scanOutput 71 40 '4000A040'
        Pixel $scanOutput 71 65 '8000A040'
        Pixel $scanOutput 71 140 '8000A040'
    }
    $null = Run @('edit',$extractSource,$extractSource,'layer-visible:1')
    $null = Run @('edit',$extractSource,$extractFlat)
    $null = Run @('extract',$extractFlat,$extractReference,'active',$rect,$hole)
    $null = Run @('extract',$extractSource,$extracted,'merged',$rect,$hole)
    Assert ((Get-FileHash $extracted).Hash -eq (Get-FileHash $extractReference).Hash) 'Scoped composite differs from the full composite crop.'

    $trim=Join-Path $root 'trimmed.fw3edit'
    $null=Run @('new','32','24','00000000',$trim,'stroke:1:0A224466:10,8;2,8','layer-opacity:5',
        'select-rect:replace:10,8,1,1','mask-set','select-clear',
        'layer-add:Below threshold','stroke:1:01224466:1,1','layer-opacity:49',
        'layer-add:Visible tint','stroke:1:80998877:20,16','layer-mode:difference',
        'layer-add:Hidden','fill:FFFFFFFF','layer-visible:0','trim')
    $dimensions=Run @('info',$trim)
    Assert ($dimensions.width -eq 11 -and $dimensions.height -eq 9) 'Trim ignored the effective layer alpha.'
    Pixel $trim 0 0 '01224466'
    Pixel $trim 10 8 '80998877'
    $null=Run @('new','8','6','00000000',$trim,'trim')
    $dimensions=Run @('info',$trim)
    Assert ($dimensions.width -eq 1 -and $dimensions.height -eq 1) 'Transparent trim did not produce a 1x1 image.'
    $trimSource=Join-Path $root 'trim-source.fw3edit'
    $null=Run @('new','24','20','00000000',$trimSource,'vector-add:shape:rect-fill:pixel:1:FF336699:3,4,20,15')
    $null=Run @('edit',$trimSource,$trim,'select-ellipse:replace:5,6,7,5','trim')
    $dimensions=Run @('info',$trim)
    Assert ($dimensions.width -eq 17 -and $dimensions.height -eq 11) 'Trim used the selection instead of visible bounds.'
    Pixel $trim 16 10 'FF336699'
    Assert ((Run @('layers',$trim)).layers[1].object -match ':shape:rect-fill:') 'Trim flattened the selected vector.'

    $null=Run @('new','24','20','FF102030',$trimSource,'layer-add:Center','stroke:3:FFCC7722:10,10')
    $null=Run @('edit',$trimSource,$trim,'crop:0,0,24,20','trim')
    Assert ((Get-FileHash $trimSource).Hash -eq (Get-FileHash $trim).Hash) 'Full-canvas crop or trim rewrote layer data.'
    $null=Run @('edit',$trimSource,$trim,'select-ellipse:replace:5,6,7,5','trim','fill:FF2200EE')
    Pixel $trim 0 0 'FF102030'
    Pixel $trim 8 8 'FF2200EE'
    $null=Run @('new','9','9','FF102030',$trim,'select-ellipse:replace:0,0,9,9','crop:0,0,9,9')
    Pixel $trim 0 0 '00000000'
    Pixel $trim 4 4 'FF102030'

    $bitmap = Join-Path $root 'bitmap-object.fw3edit'
    # A rotation must preserve a hard red/blue edge, even with half-pixel offsets.
    $edgeTile = Join-Path $root 'edge.png'
    $null=Run @('new','2','2','FFFF0000',$edgeTile,'pencil:FF0000FF:1,0;1,1')
    foreach($matrix in '0,1,-1,0,3.5,0.5','0.8,0.6,-0.6,0.8,2,0') {
        $null=Run @('new','6','6','00000000',$bitmap,"paste-file:object:0,0:$edgeTile","vector-transform:$matrix")
        Pixel $bitmap 2 1 'FF0000FF'
        Pixel $bitmap 2 0 'FFFF0000'
    }
    $null = Run @('new','4','4','00000000',$bitmap,"paste-file:object:1,2:$scaled")
    $objectLayer = (Run @('layers',$bitmap)).layers[1]
    Assert ($objectLayer.object -eq 'matrix:1,0,0,1,1,2:bitmap:1x1') 'Image object was not saved with its original size and transform.'
    Pixel $bitmap 1 2 '80FF0000'
    $null = Run @('edit',$bitmap,$bitmap,'vector-transform:1,0,0,1,32,0')
    Pixel $bitmap 1 2 '00000000'
    $null = Run @('edit',$bitmap,$bitmap,'vector-transform:0,2,-2,0,8,-65')
    Pixel $bitmap 2 1 '80FF0000'
    Pixel $bitmap 1 1 '00000000'
    $null = Run @('edit',$bitmap,$bitmap,'layer-rasterize')
    Assert (!(Run @('layers',$bitmap)).layers[1].object) 'Rasterization retained transform metadata.'
    Pixel $bitmap 2 1 '80FF0000'

    $recipe = Join-Path $root 'recipe.txt'
    Set-Content -LiteralPath $recipe -Encoding UTF8 -Value @('resize:3x2:quality','invert')
    $batch = Run @('batch',$inputDir,$outputDir,$recipe)
    Assert ($batch.completed -eq 2 -and $batch.failed -eq 0) 'Batch did not export both images.'
    foreach ($name in 'first.png.png','second.png.png') {
        $info = Run @('info',(Join-Path $outputDir $name))
        Assert ($info.width -eq 3 -and $info.height -eq 2) 'Batch output size is wrong.'
    }
    $existing=Join-Path $outputDir 'first.png.png'
    $hash=(Get-FileHash $existing).Hash
    Remove-Item -LiteralPath (Join-Path $outputDir 'second.png.png')
    [IO.File]::WriteAllBytes((Join-Path $inputDir 'first.png'),[byte[]]@(0,1,2,3))
    [IO.File]::WriteAllBytes((Join-Path $inputDir 'third.png'),[byte[]]@(0,1,2,3))
    $diagnostics=Join-Path $root 'batch-errors.txt'
    $batch=& $Executable batch $inputDir $outputDir $recipe 2>$diagnostics | ConvertFrom-Json
    Assert ($LASTEXITCODE -eq 1 -and $batch.completed -eq 1 -and $batch.failed -eq 2) 'Batch did not keep processing after failures.'
    Assert ((Get-Content -Raw $diagnostics) -match '"first\.png": Output already exists') 'Batch did not identify the first failed input and existing destination.'
    Assert ((Get-Content -Raw $diagnostics) -match '"third\.png":') 'Batch did not report all failed files.'
    Assert ((Get-FileHash $existing).Hash -eq $hash) 'Batch replaced an existing output.'

    $null=New-Item -ItemType Directory $formatsInput
    $sameBmp=Join-Path $formatsInput 'same.bmp'
    $sameGif=Join-Path $formatsInput 'same.GIF'
    $projectInput=Join-Path $formatsInput 'source.fw3edit'
    $null=Run @('new','24','18','FF334455',$sameBmp)
    Add-Type -AssemblyName System.Drawing
    $gifFrame=[Drawing.Bitmap]::new($sameBmp)
    try {$gifFrame.Save($sameGif,[Drawing.Imaging.ImageFormat]::Gif)} finally {$gifFrame.Dispose()}
    $null=Run @('new','24','18','00000000',$projectInput,
        'vector-add:shape:rect-fill:pixel:1:FFEE4411:5,4,19,15')
    Set-Content -LiteralPath $recipe -Encoding UTF8 -Value '# convert formats'
    $batch=Run @('batch',$formatsInput,$formatsOutput,$recipe,'--format','fw3edit')
    Assert ($batch.completed -eq 3 -and $batch.failed -eq 0) 'Project batch skipped a supported input'
    Assert (Test-Path -LiteralPath (Join-Path $formatsOutput 'same.bmp.fw3edit')) 'BMP input output was lost'
    Assert (Test-Path -LiteralPath (Join-Path $formatsOutput 'same.GIF.fw3edit')) 'Same-stem GIF output was lost'
    $indexed=Run @('layers',(Join-Path $formatsOutput 'source.fw3edit.fw3edit'))
    Assert ($indexed.layers.Count -eq 2 -and $indexed.layers[1].object) 'Project batch flattened a vector'
    $batch=Run @('batch',$formatsInput,$formatsOutput,$recipe,
        '--jpeg-background','224466','--format','jpeg','--jpeg-quality','100')
    Assert ($batch.completed -eq 3 -and $batch.failed -eq 0) 'Batch JPEG options failed'
    $sample=Run @('info',(Join-Path $formatsOutput 'same.GIF.jpg'))
    Assert ($sample.width -eq 24 -and $sample.height -eq 18) 'GIF to JPEG dimensions changed'
    & $Executable batch $formatsInput $formatsOutput $recipe --format bmp --jpeg-quality 80 2>$null | Out-Null
    Assert ($LASTEXITCODE -eq 2 -and !(Get-ChildItem -LiteralPath $formatsOutput -Filter '*.bmp')) 'Accepted JPEG flags for BMP batch'

    # GIF logical screen 8 by 6, with a 2 by 2 frame offset from its top left.
    $offsetGif=Join-Path $root 'offset.gif'
    $offsetPng=Join-Path $root 'offset.png'
    $gifBytes=[byte[]]@(71,73,70,56,57,97,8,0,6,0,128,0,0,17,34,51,238,68,17,33,249,4,1,0,0,0,0,44,3,0,1,0,2,0,2,0,0,2,4,12,195,48,5,0,59)
    [IO.File]::WriteAllBytes($offsetGif,$gifBytes)
    $layout=Run @('info',$offsetGif)
    Assert ($layout.width -eq 8 -and $layout.height -eq 6) 'GIF info measured the frame rather than the logical screen'
    $null=Run @('edit',$offsetGif,$offsetPng)
    Pixel $offsetPng 0 0 '00000000'
    Pixel $offsetPng 3 1 'FFEE4411'
    Pixel $offsetPng 4 2 'FFEE4411'
    Pixel $offsetPng 5 2 '00000000'
    Pixel $offsetGif 5 2 '00000000'
    Assert ((Run @('sample',$offsetGif,3,1,2)).argb -eq (Run @('sample',$offsetPng,3,1,2)).argb) 'Transparent GIF sample mismatch'
    $gifBytes[22]=0 # Disable transparency so the logical screen uses the global background color.
    $gifBytes[30]=4 # Move the frame to the last two rows, with a nonzero horizontal offset.
    [IO.File]::WriteAllBytes($offsetGif,$gifBytes)
    $null=Run @('edit',$offsetGif,$offsetPng)
    Pixel $offsetPng 0 0 'FF112233'
    Pixel $offsetPng 3 5 'FFEE4411'
    Pixel $offsetPng 5 5 'FF112233'
    Pixel $offsetGif 5 5 'FF112233'
    Assert ((Run @('sample',$offsetGif,3,5,1)).argb -eq (Run @('sample',$offsetPng,3,5,1)).argb) 'GIF sample at frame boundary changed'

    # Four transparent frames exercise retained pixels and both restore modes.
    $animated=Join-Path $root 'animation.gif'
    [IO.File]::WriteAllBytes($animated,[byte[]]@(
        71,73,70,56,57,97,8,0,6,0,129,0,0,17,34,51,238,68,17,17,170,68,17,68,238,
        33,249,4,5,0,0,0,0,44,1,0,1,0,2,0,2,0,0,2,4,12,195,48,5,0,
        33,249,4,9,0,0,0,0,44,5,0,1,0,2,0,2,0,0,2,4,20,69,81,5,0,
        33,249,4,13,0,0,0,0,44,1,0,1,0,2,0,2,0,0,2,4,28,199,113,5,0,
        33,249,4,5,0,0,0,0,44,2,0,1,0,2,0,1,0,0,2,2,4,85,0,59))
    Assert ((Run @('info',$animated)).frames -eq 4) 'GIF frame count changed'
    $null=Run @('frame',$animated,'2',$offsetPng)
    Pixel $offsetPng 1 1 'FFEE4411'
    Pixel $offsetPng 5 1 'FF11AA44'
    $null=Run @('frame',$animated,'3',$offsetPng)
    Pixel $offsetPng 1 1 'FF1144EE'
    Pixel $offsetPng 5 1 '00000000'
    $null=Run @('frame',$animated,'4',$offsetPng)
    Pixel $offsetPng 1 1 'FFEE4411'
    Pixel $offsetPng 2 1 'FFEE4411'
    Pixel $offsetPng 3 1 'FF11AA44'
    Pixel $offsetPng 5 1 '00000000'
    $frameHash=(Get-FileHash -LiteralPath $offsetPng).Hash
    & $Executable frame $animated 5 $offsetPng 2>$null | Out-Null
    Assert ($LASTEXITCODE -ne 0 -and (Get-FileHash -LiteralPath $offsetPng).Hash -eq $frameHash) 'Invalid frame replaced the output'
    $imported=Join-Path $root 'frame-layer.fw3edit'
    $null=Run @('new','8','6','00000000',$imported,"layer-import-frame:2:$animated")
    Pixel $imported 5 1 'FF11AA44'
    Assert ((Run @('layers',$imported)).layers.Count -eq 2) 'Source frame was not imported as a layer'
    $saved=Join-Path $root 'saved-selection.fw3edit'
    $rerendered=Join-Path $root 'saved-selection-edit.fw3edit'
    $null=Run @('new','160','100','FF202020',$saved,'select-ellipse:replace:8,8,80,72',
        'select-ellipse:subtract:25,25,14,14','select-save:Sight')
    Assert ((Run @('selections',$saved)).selections[0] -eq 'Sight') 'Saved selection was not listed'
    $null=Run @('edit',$saved,$rerendered,'select-load:Sight','fill:FFFF0000','select-remove:Sight')
    Pixel $rerendered 20 25 'FFFF0000'
    Pixel $rerendered 30 30 'FF202020'
    Assert ((Run @('selections',$rerendered)).selections.Count -eq 0) 'Named selection was not removed'
    $ref=Join-Path $root 'selection-reference.png'
    $actual=Join-Path $root 'selection-result.png'
    foreach($geometry in 'rotate90','rotate90-ccw','rotate180','flip-x','flip-y','rotate:35:expand:nearest',
        'canvas:177x129:bottom-right','crop:21,14,85,55','resize:320x200:nearest') {
        $null=Run @('edit',$saved,$ref,'select-load:Sight','fill:FFFF0000','select-clear',$geometry)
        $null=Run @('edit',$saved,$rerendered,$geometry)
        $null=Run @('edit',$rerendered,$actual,'select-load:Sight','fill:FFFF0000')
        Assert ((Get-FileHash $ref).Hash -eq (Get-FileHash $actual).Hash) "Named selection drifted after $geometry"
    }
    $null=Run @('edit',$saved,$rerendered,'select-rect:replace:140,80,20,20','select-save:Corner','select-clear',
        'crop:130,70,20,20','rotate90')
    $names=(Run @('selections',$rerendered)).selections
    Assert ($names.Count -eq 1 -and $names[0] -eq 'Corner') 'Clipped selections did not match canvas'
    $null=Run @('edit',$rerendered,$actual,'select-load:Corner','fill:FF118833')
    Pixel $actual 0 10 'FF118833'
    Pixel $actual 10 10 'FF202020'
    $null=Run @('new','32','32','FF112233',$rerendered,'select-ellipse:replace:0,0,32,32',
        'select-save:A','select-save:B','select-save:C','select-save:D','select-save:E')
    $before=(Get-FileHash $rerendered).Hash
    & $Executable edit $rerendered $rerendered resize:4096x4096:nearest 2>$null | Out-Null
    Assert ($LASTEXITCODE -ne 0 -and (Get-FileHash $rerendered).Hash -eq $before) 'Exceeded saved mask budget or changed original'
    $null=Run @('new','12','8','807F6271',$rerendered,'curves:red:0,0;127,220;255,255','levels:blue:0,100,200')
    Pixel $rerendered 5 5 '80DC6290'
    'Quality/alpha, levels, curves, saved selections, blur, sharpen, masks, paste/extract and batch passed.'
} finally {
    foreach ($dir in $inputDir,$outputDir,$recoveryDir,$formatsInput,$formatsOutput,$root) {
        if (!(Test-Path -LiteralPath $dir)) { continue }
        foreach ($file in Get-ChildItem -LiteralPath $dir -File) { Remove-Item -LiteralPath $file.FullName }
        Remove-Item -LiteralPath $dir
    }
}
