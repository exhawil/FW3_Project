param([string]$Executable = (Join-Path $PSScriptRoot '../build/Release/fw3imgedit.exe'))
$ErrorActionPreference='Stop'
$Executable=(Resolve-Path $Executable).Path
Add-Type -AssemblyName System.Drawing
$root=Join-Path ([IO.Path]::GetTempPath()) ('fw3-draw-test-'+[guid]::NewGuid())
New-Item -ItemType Directory $root | Out-Null
function Run([string[]] $command) {
    $result=& $Executable @command
    if($LASTEXITCODE){throw "ImageEdit failed ($command)"}
    $result | ConvertFrom-Json
}
function Inspect([string]$path,[bool]$soft) {
    $bitmap=[Drawing.Bitmap]::new($path)
    try {
        $partial=0;$word=0;$second=0
        if($bitmap.GetPixel(60,54).A -ne 128 -or $bitmap.GetPixel(60,54).R -ne 237){throw 'Ellipse color or alpha mismatch'}
        if($bitmap.GetPixel(6,6).A){throw 'Drawing escaped its selection'}
        for($y=8;$y -lt 103;$y++) {
            for($x=8;$x -lt 116;$x++){
                $a=$bitmap.GetPixel($x,$y).A
                if($a -gt 0 -and $a -lt 128){++$partial}
            }
            for($x=125;$x -lt 212;$x++){
                if($bitmap.GetPixel($x,$y).A){
                    if($y -lt 43){++$word}else{++$second}
                }
            }
        }
        if(($soft -and $partial -lt 50) -or (!$soft -and $partial -ne 0)){throw 'Edge coverage did not match antialiasing mode'}
        if($word -lt 50 -or $second -lt 50){throw 'Unicode text or line breaks did not render'}
    }finally{$bitmap.Dispose()}
}
try {
    $brush=Join-Path $root 'soft-brush.fw3edit'
    $null=Run @('new','96','64','00000000',$brush,'stroke:21,50,20:FFFF0000:8,32;84,32;8,32')
    if((Run @('sample',$brush,'64','32')).argb -ne '80FF0000' -or
       (Run @('sample',$brush,'64','38')).argb -ne '64FF0000' -or
       (Run @('sample',$brush,'64','43')).argb -ne '00000000'){throw 'Soft brush accumulated within a stroke or lost its falloff'}
    $null=Run @('new','96','64','FFFF0000',$brush,'stroke:21,50,100:800000FF:8,32;84,32;8,32')
    if((Run @('sample',$brush,'64','32')).argb -ne 'FFBF0040'){throw 'Brush opacity changed destination alpha or accumulated'}
    foreach($eraser in 'erase','mask-erase') {
        $null=Run @('new','96','64','FF112233',$brush,"${eraser}:21,50,20:8,32;84,32;8,32")
        if((Run @('sample',$brush,'64','32')).argb -ne '80112233' -or
           (Run @('sample',$brush,'64','38')).argb -ne '9B112233'){throw 'Partial erase failed on a layer or a mask'}
    }
    $null=Run @('new','96','64','00000000',$brush,'stroke:21,100,100,smooth:FFFF0000:8,32;84,32;8,32')
    if((Run @('sample',$brush,'8','32')).argb -ne 'FFFF0000' -or
       (Run @('sample',$brush,'1','40')).argb -notmatch '^(?!00|FF)[0-9A-F]{2}FF0000$' -or
       (Run @('sample',$brush,'0','40')).argb -ne '00000000'){throw 'Hard brush antialiasing lost the core or edge coverage'}
    $single=Join-Path $root 'smooth-single.fw3edit'
    $null=Run @('new','96','64','00000000',$single,'stroke:21,100,100,smooth:FFFF0000:8,32;84,32')
    if((Get-FileHash $brush).Hash -ne (Get-FileHash $single).Hash){throw 'Antialiased brush accumulated while retracing'}
    $null=Run @('new','96','64','00000000',$brush,'stroke:21,100,100,pixel:FFFF0000:8,32;84,32')
    if((Run @('sample',$brush,'1','40')).argb -ne '00000000'){throw 'Pixel brush no longer has a hard edge'}
    foreach($eraser in 'erase','mask-erase') {
        $null=Run @('new','96','64','FF112233',$brush,"${eraser}:21,100,100,smooth:8,32;84,32")
        if((Run @('sample',$brush,'8','32')).argb -ne '00000000' -or
           (Run @('sample',$brush,'1','40')).argb -notmatch '^(?!00|FF)[0-9A-F]{2}112233$'){
            throw 'Antialiased erasing lost the core or edge coverage'
        }
    }
    $null=Run @('new','96','64','FFFF0000',$brush,'select-rect:replace:0,0,45,64','fill:FF0000FF',
        'select-rect:replace:45,0,51,64','clone:21,100,100,smooth:28,32:55,32')
    if((Run @('sample',$brush,'55','32')).argb -ne 'FF0000FF' -or
       (Run @('sample',$brush,'48','40')).argb -notmatch '^FF(?!FF0000|0000FF)' -or
       (Run @('sample',$brush,'47','40')).argb -ne 'FFFF0000'){throw 'Antialiased clone failed to blend the source at the edge'}
    $clone=Join-Path $root 'clone.fw3edit'
    $null=Run @('new','140','4','FF102030',$clone,'pencil:FFCC3300:62,2','pencil:80FFAA00:63,2',
        'pencil:00000000:64,2','clone:1:62,2:63,2;66,2','pencil:FF226688:139,1','clone:1:139,1:132,1;136,1')
    if((Run @('sample',$clone,'63','2')).argb -ne 'FFCC3300' -or
       (Run @('sample',$clone,'64','2')).argb -ne '80FFAA00' -or
       (Run @('sample',$clone,'65','2')).argb -ne '00000000' -or
       (Run @('sample',$clone,'66','2')).argb -ne 'FF102030' -or
       (Run @('sample',$clone,'132','1')).argb -ne 'FF226688' -or
       (Run @('sample',$clone,'133','1')).argb -ne 'FF102030'){throw 'Clone lost source pixels across a tile boundary or sampled outside the canvas'}
    $null=Run @('new','12','12','FF102030',$clone,'select-rect:replace:0,0,3,3','fill:FF33AA77',
        'select-rect:replace:5,5,3,3','select-rect:subtract:6,6,1,1','clone:1:0,0:5,5;7,7')
    if((Run @('sample',$clone,'5','5')).argb -ne 'FF33AA77' -or
       (Run @('sample',$clone,'6','6')).argb -ne 'FF102030' -or
       (Run @('sample',$clone,'7','7')).argb -ne 'FF33AA77'){throw 'Clone ignored the destination selection'}
    $null=Run @('new','140','4','FF102030',$clone,'pencil:FFCC3300:62,2','pencil:FFFFAA00:63,2',
        'layer-add:Hidden','fill:FF0000FF','layer-visible:0','layer-add:Retouch','clone-merged:1:62,2:63,2;65,2')
    if((Run @('sample',$clone,'63','2','0','3')).argb -ne 'FFCC3300' -or
       (Run @('sample',$clone,'64','2','0','3')).argb -ne 'FFFFAA00' -or
       (Run @('sample',$clone,'63','2','0','1')).argb -ne 'FFFFAA00' -or
       (Run @('sample',$clone,'62','2','0','3')).argb -ne '00000000'){throw 'Merged clone changed the source or failed to paint onto the empty layer'}
    $null=Run @('new','140','4','FF102030',$clone,'pencil:FFCC3300:62,2','pencil:FFFFAA00:63,2',
        'clone-merged:1:62,2:63,2;65,2')
    if((Run @('sample',$clone,'64','2')).argb -ne 'FFFFAA00'){throw 'Merged clone lost the snapshot when the composite was the active layer'}
    $strengthSource=Join-Path $root 'clone-strength-source.fw3edit'
    $null=Run @('new','24','8','FFFF0000',$strengthSource,'select-rect:replace:1,1,5,1','fill:FF0000FF',
        'select-rect:replace:7,1,1,1','clear-pixels')
    $null=Run @('edit',$strengthSource,$clone,'clone:1,50:1,1:12,1;15,1;12,1',
        'clone:1,50:7,1:21,1')
    if((Run @('sample',$clone,'12','1')).argb -ne 'FF800080' -or
       (Run @('sample',$clone,'15','1')).argb -ne 'FF800080' -or
       (Run @('sample',$clone,'21','1')).argb -ne '80FF0000'){throw 'Clone strength accumulated within a stroke or lost alpha'}
    $null=Run @('edit',$strengthSource,$clone,'clone-merged:1,0:1,1:12,1;15,1')
    if((Get-FileHash $clone).Hash -ne (Get-FileHash $strengthSource).Hash){throw 'Zero clone strength modified the project'}
    $null=Run @('edit',$strengthSource,$clone,'layer-add:Retouch','clone-merged:1,50:1,1:12,1;15,1;12,1')
    if((Run @('sample',$clone,'12','1','0','2')).argb -ne '800000FF'){throw 'Merged clone did not apply strength to a new raster layer'}
    $null=Run @('new','12','6','FF19AF00',$clone,'pencil:FFF240FF:2,1','clone:1,25:2,1:7,5')
    if((Run @('sample',$clone,'7','5')).argb -ne 'FF4F9340'){throw 'Opaque clone blend rounded a color channel incorrectly'}
    $heal=Join-Path $root 'heal.fw3edit'
    $null=Run @('new','128','40','FF604030',$heal,'select-rect:replace:0,0,40,40','fill:FF203040',
        'select-clear','pencil:FF303844:20,20','pencil:FF000000:70,20;74,20','pencil:FF000000:70,21')
    $null=Run @('edit',$heal,$clone,'layer-add:Retouch','select-rect:replace:70,20,5,1','mask-set',
        'heal-merged:9:20,20:70,20;74,20;70,20')
    if((Run @('sample',$clone,70,20)).argb -ne 'FF704834' -or
       (Run @('sample',$clone,74,20)).argb -ne 'FF604030' -or
       (Run @('sample',$clone,70,20,0,1)).argb -ne 'FF000000' -or
       (Run @('sample',$clone,70,21,0,2)).argb -ne '00000000'){throw 'Healing changed source, texture or selection'}
    $null=Run @('edit',$heal,$clone,'heal:9,50,70,smooth:20,20:70,20;75,20;70,20')
    if((Run @('sample',$clone,70,20)).argb -ne 'FF38241A'){throw 'Healing strength accumulated'}
    $null=Run @('edit',$heal,$clone,'select-rect:replace:70,20,1,1','clear-pixels','fill:80000000','select-clear',
        'heal:9:20,20:70,20','layer-add:Retouch','heal-merged:9:20,20:70,20')
    if((Run @('sample',$clone,70,20)).argb -ne '80704834' -or
       (Run @('sample',$clone,70,20,0,2)).argb -ne '00000000'){throw 'Healing changed edge alpha'}
    foreach($invalid in 'heal:1:128,0:0,0','heal-merged:3,101:1,1:20,20','mask-heal:9:20,20:70,20') {
        & $Executable edit $heal $clone $invalid 2>$null | Out-Null
        if(!$LASTEXITCODE){throw "Invalid healing command accepted $invalid"}
    }
    & $Executable edit $heal $clone layer-lock:1 heal:9:20,20:70,20 2>$null | Out-Null
    if(!$LASTEXITCODE){throw 'Healed a locked layer'}
    $softSource=Join-Path $root 'soft-clone-source.fw3edit'
    $softOnce=Join-Path $root 'soft-clone-once.fw3edit'
    $null=Run @('new','44','24','FFFF0000',$softSource,'select-rect:replace:0,0,18,24','fill:FF0000FF')
    $null=Run @('edit',$softSource,$softOnce,'clone:11,100,0:7,10:25,10;32,10')
    $null=Run @('edit',$softSource,$clone,'clone:11,100,0:7,10:25,10;32,10;25,10')
    if((Get-FileHash $clone).Hash -ne (Get-FileHash $softOnce).Hash -or
       (Run @('sample',$clone,'27','10')).argb -ne 'FF0000FF' -or
       (Run @('sample',$clone,'27','14')).argb -notmatch '^FF(?!FF0000|0000FF)' -or
       (Run @('sample',$clone,'27','16')).argb -ne 'FFFF0000'){throw 'Soft clone did not feather or accumulated when retracing a stroke'}
    $null=Run @('edit',$softSource,$clone,'layer-add:Retouch','clone-merged:11,50,0:7,10:25,10;32,10')
    if((Run @('sample',$clone,'27','10','0','2')).argb -ne '800000FF' -or
       (Run @('sample',$clone,'27','14','0','2')).argb -notmatch '^(?!80|00)[0-9A-F]{2}0000FF$'){
        throw 'Soft merged clone did not apply strength to its transparent destination'
    }
    $cloneFixture=Join-Path $root 'clone-diagonal-source.fw3edit'
    $brushReference=Join-Path $root 'clone-diagonal-reference.fw3edit'
    $null=Run @('new','280','200','FF102030',$cloneFixture,'select-rect:replace:0,0,140,200','fill:FF44CC77')
    $clip=@('select-ellipse:replace:144,9,130,175','select-rect:subtract:202,80,15,22')
    $null=Run (@('edit',$cloneFixture,$clone)+$clip+@('clone:13:25,24:149,24;252,170'))
    $null=Run (@('edit',$cloneFixture,$brushReference)+$clip+@('stroke:13:FF44CC77:149,24;252,170'))
    if((Get-FileHash $clone).Hash -ne (Get-FileHash $brushReference).Hash){throw 'Merged clone spans changed diagonal brush coverage'}

    $pencil=Join-Path $root 'pencil.fw3edit'
    $null=Run @('new','12','12','FF102030',$pencil,'select-rect:replace:2,2,6,6','select-rect:subtract:4,4,1,1',
        'pencil:8022AA99:10,10;0,0')
    if((Run @('sample',$pencil,'3','3','0','1')).argb -ne '8022AA99' -or
       (Run @('sample',$pencil,'4','4','0','1')).argb -ne 'FF102030' -or
       (Run @('sample',$pencil,'3','4','0','1')).argb -ne 'FF102030' -or
       (Run @('sample',$pencil,'9','9','0','1')).argb -ne 'FF102030'){throw 'Pencil width, alpha replacement, or clipping changed'}

    $annotations=Join-Path $root 'annotations.fw3edit'
    $cropped=Join-Path $root 'crop-annotations.fw3edit'
    $null=Run @('new','64','48','00000000',$annotations,
        'vector-add:shape:arrow:pixel:5:FFFF4422:6,18,50,18',
        'vector-add:shape:highlight:pixel:1:60FFDD30:8,28,50,38')
    $layers=(Run @('layers',$annotations)).layers
    if($layers[1].object -notmatch '^shape:arrow:' -or $layers[2].object -notmatch '^shape:highlight:' -or
       (Run @('sample',$annotations,'22','18')).argb -ne 'FFFF4422' -or
       (Run @('sample',$annotations,'37','11')).argb -ne 'FFFF4422' -or
       (Run @('sample',$annotations,'15','30')).argb -ne '60FFDD30'){throw 'Arrow or highlight failed to render and round-trip'}
    $null=Run @('edit',$annotations,$cropped,'crop:2,3,56,40')
    $info=Run @('info',$cropped)
    $layers=(Run @('layers',$cropped)).layers
    if($info.width -ne 56 -or $info.height -ne 40 -or
       $layers[1].object -notmatch ':shape:arrow:' -or
       (Run @('sample',$cropped,'20','15')).argb -ne 'FFFF4422'){throw 'Crop failed to retain editable annotations'}

    $asset=Join-Path $root 'wide asset.png'
    $rounded=Join-Path $root 'rounded.fw3edit'
    $roundScaled=Join-Path $root 'rounded-scaled.fw3edit'
    $null=Run @('new','96','64','00000000',$rounded,
        'vector-add:shape:round-rect-fill:pixel:4:FF22AA99:8,8,56,40,12:FF3355CC')
    if((Run @('layers',$rounded)).layers[1].object -ne 'shape:round-rect-fill:pixel:4:FF22AA99:8,8,56,40,12:FF3355CC' -or
       (Run @('sample',$rounded,'8','8')).argb -ne '00000000' -or
       (Run @('sample',$rounded,'32','20')).argb -ne 'FF22AA99' -or
       (Run @('sample',$rounded,'32','7')).argb -ne 'FF3355CC'){throw 'Rounded vector lost its radius, fill, or outline'}
    $null=Run @('edit',$rounded,$roundScaled,'vector-transform:1.5,0,0,0.75,0,0')
    if((Run @('sample',$roundScaled,'9','18')).argb -ne '00000000' -or
       (Run @('sample',$roundScaled,'10','18')).argb -ne 'FF3355CC' -or
       (Run @('sample',$roundScaled,'48','4')).argb -ne 'FF3355CC'){throw 'Rounded stroke scaled with the geometry'}
    $null=Run @('edit',$rounded,$roundScaled,'vector-edit:shape:round-rect:pixel:4:FF3355CC:8,8,56,40,0')
    if((Run @('sample',$roundScaled,'8','8')).argb -ne 'FF3355CC' -or
       (Run @('sample',$roundScaled,'32','20')).argb -ne '00000000'){throw 'Editing the rounded rectangle failed'}
    $withoutOutline='shape:round-rect-fill:pixel:4:FF22AA99:8,8,56,40,12:FF3355CC,0'
    $null=Run @('edit',$rounded,$roundScaled,"vector-edit:$withoutOutline")
    if((Run @('layers',$roundScaled)).layers[1].object -ne $withoutOutline -or
       (Run @('sample',$roundScaled,'32','7')).argb -ne '00000000' -or
       (Run @('sample',$roundScaled,'32','20')).argb -ne 'FF22AA99'){throw 'Disabled outline hid the fill or lost the stroke color'}
    $roundedOverlap=Join-Path $root 'rounded-overlap.fw3edit'
    $null=Run @('new','80','64','00000000',$roundedOverlap,'select-ellipse:replace:25,4,20,40',
        'shape:round-rect-fill:aa:4:8022AA99:8,8,56,40,12:90FFCC55')
    if((Run @('sample',$roundedOverlap,'34','8')).argb -ne 'C8C1C368' -or
       (Run @('sample',$roundedOverlap,'34','7')).argb -ne '90FFCC55' -or
       (Run @('sample',$roundedOverlap,'34','20')).argb -ne '8022AA99' -or
       (Run @('sample',$roundedOverlap,'20','20')).argb -ne '00000000'){throw 'Rounded fill and stroke compositing or selection clipping changed'}

    $placed=Join-Path $root 'placed.fw3edit'
    $null=Run @('new','120','80','FF008877',$asset)
    $null=Run @('new','64','64','00000000',$placed,"paste-file:object:center:$asset")
    Remove-Item -LiteralPath $asset
    $layers=(Run @('layers',$placed)).layers
    if($layers[1].object -notmatch ':bitmap:120x80' -or
       (Run @('pick-object',$placed,'31','30')).layer -ne 2 -or
       $null -ne (Run @('pick-object',$placed,'31','3')).layer -or
       (Run @('sample',$placed,'31','30')).argb -ne 'FF008877' -or
       (Run @('sample',$placed,'31','3')).argb -ne '00000000'){throw 'Centered placement did not fit or did not embed the full image'}

    $pick=Join-Path $root 'pick.fw3edit'
    $null=Run @('new','64','64','00000000',$pick,
        'vector-add:shape:rect-fill:pixel:1:FF334466:8,8,56,56',
        'vector-add:shape:rect:pixel:4:FFFF0000:16,16,48,48',
        'select-rect:replace:20,0,44,64','mask-set')
    if((Run @('pick-object',$pick,'30','30')).layer -ne 2 -or
       (Run @('pick-object',$pick,'30','30','25')).layer -ne 2 -or
       (Run @('pick-object',$pick,'63','63','12')).layer -ne 2 -or
       (Run @('pick-object',$pick,'0','0','25')).layer -ne 3 -or
       (Run @('pick-object',$pick,'30','16')).layer -ne 3 -or
       (Run @('pick-object',$pick,'17','16')).layer -ne 2 -or
       $null -ne (Run @('pick-object',$pick,'6','20')).layer -or
       (Run @('pick-object',$pick,'6','20','2')).layer -ne 2) {
        throw 'Object picking ignored a hollow shape, a mask, or nearby-only fallback.'
    }
    foreach($invalid in @(@('64','0'),@('0','64'),@('0','0','26'))){
        & $Executable pick-object $pick @invalid 2>$null | Out-Null
        if(!$LASTEXITCODE){throw "Invalid pick accepted $invalid"}
    }
    $badPick=Join-Path $root 'bad-pick.fw3edit'
    [IO.File]::WriteAllBytes($badPick,[byte[]]([IO.File]::ReadAllBytes($pick)+0))
    & $Executable pick-object $badPick 30 30 2>$null | Out-Null
    if(!$LASTEXITCODE){throw 'Picking accepted unexpected trailing project data'}
    $null=Run @('edit',$pick,$pick,'vector-add:shape:rect-fill:pixel:1:10FF0000:20,20,40,40','layer-opacity:1')
    if((Run @('pick-object',$pick,'30','30')).layer -ne 2){throw 'Visually transparent object intercepted a hit.'}
    $stroke=Join-Path $root 'brush.png'
    $dabs=Join-Path $root 'brush-dabs.png'
    foreach($diameter in 1,8,15) {
        $selection=@('select-ellipse:replace:3,2,71,39','select-rect:subtract:24,20,11,8')
        $oneSegment=@("stroke:${diameter}:80EE4444:68,24;2,24","stroke:${diameter}:80EE4444:29,2;29,42",
            "erase:${diameter}:12,21;12,34")
        $samples=@(68..2|ForEach-Object {"stroke:${diameter}:80EE4444:$_,24"})
        $samples+=@(2..42|ForEach-Object {"stroke:${diameter}:80EE4444:29,$_"})
        $samples+=@(21..34|ForEach-Object {"erase:${diameter}:12,$_"})
        $null=Run (@('new','80','45','00000000',$stroke)+$selection+$oneSegment)
        $null=Run (@('new','80','45','00000000',$dabs)+$selection+$samples)
        if((Get-FileHash $stroke).Hash -ne (Get-FileHash $dabs).Hash){throw "A ${diameter}px brush segment differs from individual dabs"}
    }
    $null=Run @('new','16','16','00000000',$stroke,'select-rect:replace:5,12,1,1','stroke:8:FFFFFFFF:8,8')
    if((Run @('sample',$stroke,'5','12')).argb -ne '00000000'){throw 'Brush painted a clipped corner outside its footprint'}

    foreach($mode in 'aa','pixel'){
        $path=Join-Path $root ($mode+'.png')
        $null=Run @('new','220','112','00000000',$path,'select-rect:replace:8,8,108,95',
            "shape:ellipse-fill:$($mode):1:80EDAD65:6,6,116,102",'select-clear',
            "text:$($mode):24:FFE7F6FF:125,11:한글\nFW3")
        Inspect $path ($mode -eq 'aa')
    }
    $bucket=Join-Path $root 'bucket.fw3edit'
    $ops=@('shape:rect-fill:pixel:1:FF1A2634:12,0,20,32','select-rect:replace:2,2,26,28',
        'bucket:FFE68353:0:0:0:4,6')
    $null=Run (@('new','32','32','FFFFFFFF',$bucket)+$ops)
    if((Run @('sample',$bucket,'4','6')).argb -ne 'FFE68353' -or
       (Run @('sample',$bucket,'22','6')).argb -ne 'FFFFFFFF' -or
       (Run @('sample',$bucket,'1','6')).argb -ne 'FFFFFFFF'){throw 'Connected fill escaped its region'}
    $null=Run @('edit',$bucket,$bucket,'bucket:FF3BA7A0:0:1:0:22,6','fill:00000000')
    if((Run @('sample',$bucket,'30','6')).argb -ne 'FF3BA7A0'){throw 'Global fill missed a matching pixel'}
    $separated=Join-Path $root 'disconnected.png'
    $null=Run @('new','32','32','00000000',$separated,'select-rect:replace:0,0,32,32',
        'select-rect:subtract:12,0,8,32','bucket:FF9C67D1:0:0:0:4,6')
    if((Run @('sample',$separated,'22','6')).argb -ne '00000000'){throw 'Fill crossed separated selection islands'}
    $null=Run @('new','21','12','FFFFFFFF',$bucket,'stroke:1:FF191919:8,0;8,11',
        'select-rect:replace:3,2,13,8','select-rect:subtract:5,4,2,3',
        'bucket:FF3BA7A0:0:1:0:4,6')
    if((Run @('sample',$bucket,'4','6')).argb -ne 'FF3BA7A0' -or
       (Run @('sample',$bucket,'5','6')).argb -ne 'FFFFFFFF' -or
       (Run @('sample',$bucket,'8','6')).argb -ne 'FF191919' -or
       (Run @('sample',$bucket,'15','6')).argb -ne 'FF3BA7A0' -or
       (Run @('sample',$bucket,'16','6')).argb -ne 'FFFFFFFF'){
        throw 'Global fill lost a selection hole, nonmatching color, or final partial block'
    }
    $nearTransparent=Join-Path $root 'wand-alpha.fw3edit'
    $null=Run @('new','11','3','00000000',$nearTransparent,'stroke:1:010F1011:1,1',
        'stroke:1:01706050:6,1','stroke:1:01FFFFFF:8,1','stroke:1:02101010:10,1',
        'select-wand:replace:1,1,0,1,0','fill:FFEE8833')
    if((Run @('sample',$nearTransparent,'1','1')).argb -ne 'FFEE8833' -or
       (Run @('sample',$nearTransparent,'6','1')).argb -ne 'FFEE8833' -or
       (Run @('sample',$nearTransparent,'8','1')).argb -ne '01FFFFFF' -or
       (Run @('sample',$nearTransparent,'10','1')).argb -ne '02101010'){
        throw 'Global wand changed rounded RGB or alpha distance for near-transparent pixels'
    }
    $gradient=Join-Path $root 'gradient.png'
    $null=Run @('new','48','32','00000000',$gradient,'select-rect:replace:3,2,40,28',
        'gradient:linear:FFFF0000:00000000:8,10,40,10')
    if((Run @('sample',$gradient,'24','12')).argb -ne '80FF0000' -or
       (Run @('sample',$gradient,'4','1')).argb -ne '00000000'){throw 'Gradient alpha or selection mismatch'}
    $null=Run @('new','48','32','00000000',$gradient,'gradient:radial:FFFF0000:FF0000FF:8,10,18,10')
    if((Run @('sample',$gradient,'8','20')).argb -ne 'FF0000FF'){throw 'Radial radius mismatch'}

    $pattern=Join-Path $root 'pattern.fw3edit'
    $null=Run @('new','16','16','00000000',$pattern,'select-rect:replace:1,2,12,12',
        'select-rect:subtract:3,4,1,1','pattern:checker:4:80FF0000:FF204080:2,3')
    if((Run @('sample',$pattern,'2','3')).argb -ne '80FF0000' -or
       (Run @('sample',$pattern,'6','3')).argb -ne 'FF204080' -or
       (Run @('sample',$pattern,'1','3')).argb -ne 'FF204080' -or
       (Run @('sample',$pattern,'3','4')).argb -ne '00000000' -or
       (Run @('sample',$pattern,'0','3')).argb -ne '00000000'){throw 'Pattern lost alpha, clipping, or anchor phase'}
    $null=Run @('new','16','16','00000000',$pattern,'pattern:stripes:4:FFFF2200:FF446688:0,0')
    if((Run @('sample',$pattern,'1','1')).argb -ne 'FFFF2200' -or
       (Run @('sample',$pattern,'3','2')).argb -ne 'FF446688'){throw 'Diagonal pattern is incorrect'}
    $null=Run @('new','16','16','00000000',$pattern,'pattern:dots:8:00000000:FF446688:0,0')
    if((Run @('sample',$pattern,'3','3')).argb -ne '00000000' -or
       (Run @('sample',$pattern,'7','7')).argb -ne 'FF446688'){throw 'Dot pattern lost the secondary color'}

    $snapShapes=Join-Path $root 'snap-shapes.fw3edit'
    $null=Run @('new','320','240','00000000',$snapShapes,
        'vector-add:constrain:shape:ellipse:aa:4:FF22AA99:40,40,58,8',
        'vector-add:constrain:shape:line:aa:4:FF22AA99:75,80,89,120',
        'vector-add:constrain:shape:line:aa:4:FF22AA99:20,170,66,176',
        'vector-transform:1,0,0,1,60,-30',
        'vector-add:shape:line:aa:4:FF22AA99:161,145,205,146','layer-visible:0',
        'vector-add:shape:line:aa:4:FF22AA99:150,144,200,158','vector-snap-move:10,2,12')
    $snapLayers=(Run @('layers',$snapShapes)).layers
    if($snapLayers[1].object -notmatch '40,40,72,8' -or
       $snapLayers[2].object -notmatch '75,80,75,120' -or
       $snapLayers[3].object -notmatch '20,170,66,170'){throw 'Constrained shape dimensions or axis changed'}
    if($snapLayers[5].object -notmatch '^matrix:1,0,0,1,10,2:'){throw 'Vector snap used a hidden target'}
    $null=Run @('edit',$snapShapes,$snapShapes,'vector-snap-move:-26,-6,10')
    $snapLayers=(Run @('layers',$snapShapes)).layers
    if($snapLayers[5].object -notmatch '^matrix:1,0,0,1,-24,-4:'){
        throw 'Vector snap missed a transformed endpoint or snapped to a hidden layer'
    }

    $vector=Join-Path $root 'vector.fw3edit'
    $null=Run @('new','96','72','00000000',$vector,
        'vector-add:shape:rect-fill:pixel:8:FFFFB722:12,8,44,32:FF274568',
        'vector-add:text:aa:20:FF74D6C1:55,40:한글')
    $layers=(Run @('layers',$vector)).layers
    if($layers.Count -ne 3 -or $layers[2].object -notmatch '한글'){throw 'Vector text was not stored'}
    if((Run @('sample',$vector,'20','20','0','2')).argb -ne 'FFFFB722' -or
       (Run @('sample',$vector,'10','20','0','2')).argb -ne 'FF274568'){throw 'In and Out colors do not match'}
    $null=Run @('edit',$vector,$vector,'layer-select:2','move:16,0','rotate90',
        'vector-edit:shape:rect-fill:pixel:8:FF30BAD2:12,8,44,32:FF274568',
        'layer-duplicate','layer-rasterize','fill:FFFF0080')
    $layers=(Run @('layers',$vector)).layers
    if($layers.Count -ne 4 -or $layers[1].object -notmatch '^matrix:.*FF30BAD2' -or $layers[2].object -or
       (Run @('sample',$vector,'52','36','0','2')).argb -ne 'FF30BAD2' -or
       (Run @('sample',$vector,'52','36','0','3')).argb -ne 'FFFF0080'){
        throw 'Vector transform, edit or explicit rasterization mismatch'
    }
    $transform=Join-Path $root 'transform.fw3edit'
    $null=Run @('new','64','64','00000000',$transform,
        'shape:rect-fill:pixel:1:FF00BB99:8,10,14,14','select-rect:replace:8,10,6,4',
        'pixels-transform:0,2,-2,0,58,0','bounds-transform:1,0,0,1,10,0','fill:FFEB9C5D')
    if((Run @('sample',$transform,'10','12')).argb -ne '00000000' -or
       (Run @('sample',$transform,'33','21')).argb -ne 'FF00BB99' -or
       (Run @('sample',$transform,'43','21')).argb -ne 'FFEB9C5D'){
        throw 'Rotated pixels, scaled selection or border-only transform mismatch'
    }
    $null=Run @('edit',$transform,$transform,
        'vector-add:shape:rect-fill:pixel:1:FF288AEB:5,4,12,10','vector-transform:0,1,-1,0,30,10')
    if((Run @('layers',$transform)).layers[1].object -notmatch '^matrix:0,1,-1,0,30,10:' -or
       (Run @('sample',$transform,'23','18','0','2')).argb -ne 'FF288AEB'){
        throw 'Vector affine recipe did not preserve geometry'
    }
    $copy=Join-Path $root 'vector-copy.fw3edit'
    $null=Run @('new','36','30','00000000',$copy,
        'vector-add:shape:rect-fill:pixel:1:FF288AEB:5,5,20,20',
        'select-rect:replace:7,7,5,5','mask-set','vector-duplicate:1,0,0,1,15,-3')
    $copied=(Run @('layers',$copy)).layers
    if($copied.Count -ne 3 -or !$copied[1].mask -or !$copied[2].mask -or
       $copied[2].object -notmatch '^matrix:1,0,0,1,15,-3:shape:'){
        throw 'Moving duplicate did not preserve editable vector and mask'
    }
    if((Run @('sample',$copy,'8','8')).argb -ne 'FF288AEB' -or
       (Run @('sample',$copy,'23','5')).argb -ne 'FF288AEB' -or
       (Run @('sample',$copy,'25','11')).argb -ne '00000000'){
        throw 'Copy translation changed the source or failed to move the mask'
    }
    $result=Start-Process -FilePath $Executable -ArgumentList @('edit',('"' + $transform + '"'),
        ('"' + $transform + '"'),'select-all','bounds-transform:0,0,0,0,0,0') -Wait -PassThru -WindowStyle Hidden
    if($result.ExitCode -eq 0){throw 'Noninvertible selection transform was accepted'}
    $styled=Join-Path $root 'styled.fw3edit'
    $styledOutput=Join-Path $root 'styled.png'
    $null=Run @('new','420','200','00000000',$styled,
        'vector-add:styled-text:aa:50:FFFFFFFF:32,30:2,1,2,FFFF2462,2:한글 FW3')
    if((Run @('layers',$styled)).layers[1].object -notmatch ':2,1,2,FFFF2462,2:한글 FW3$'){
        throw 'Text style was not stored as vector metadata'
    }
    $null=Run @('edit',$styled,$styledOutput)
    $fx=[Drawing.Bitmap]::new($styledOutput)
    try {
        $cyan=0;$red=0;$core=0
        for($y=4;$y -lt 130;++$y) {
            for($x=4;$x -lt 360;++$x) {
                $p=$fx.GetPixel($x,$y)
                if($p.A -gt 3 -and $p.B -gt 160 -and $p.G -gt 150 -and $p.R -lt 135){++$cyan}
                if($p.A -gt 200 -and $p.R -gt 200 -and $p.G -lt 85){++$red}
                if($p.A -gt 200 -and $p.R -gt 225 -and $p.G -gt 225 -and $p.B -gt 225){++$core}
            }
        }
        if($cyan -lt 100 -or $red -lt 100 -or $core -lt 100){throw 'Neon, outline or text fill pixels are missing'}
    }finally{$fx.Dispose()}
    $null=Run @('edit',$styled,$styled,
        'vector-edit:styled-text:aa:45:FFD7FFF1:22,36:1,0,0,00000000,1:그림자와 가는 글자',
        'vector-transform:1,0,0,1,10,10')
    if((Run @('layers',$styled)).layers[1].object -notmatch '^matrix:.*:1,0,0,00000000,1:그림자와 가는 글자$'){
        throw 'Light text with shadow could not be edited and moved'
    }
    $lineStyles=Join-Path $root 'line-styles.fw3edit'
    $lineImage=Join-Path $root 'line-styles.png'
    $dashedLine='ink-style:0,100,100,default,3,4,1:shape:line:aa:8:FF104050:24,36,212,36'
    $smoothBox='ink-style:4,200,80,FFFF2060,0,-1,-1:shape:rect-fill:aa:8:FF202020:48,85,160,135'
    $smoothText='ink-style:4,150,70,FF30F094,0,-1,-1:text:aa:40:FFFFFFFF:35,150:Test'
    $null=Run @('new','240','225','00000000',$lineStyles,
        "vector-add:$dashedLine","vector-add:$smoothBox","vector-add:$smoothText")
    $stored=(Run @('layers',$lineStyles)).layers
    if($stored[1].object -ne $dashedLine -or $stored[2].object -ne $smoothBox -or
       $stored[3].object -notmatch '^ink-style:4,150,70,FF30F094,0,-1,-1:styled-text:'){
        throw 'Arrowheads, dash or custom effect did not survive reopening'
    }
    $null=Run @('edit',$lineStyles,$lineImage)
    $bitmap=[Drawing.Bitmap]::new($lineImage)
    try {
        $shaft=@(for($x=54;$x -lt 182;++$x){$bitmap.GetPixel($x,36).A})
        if(0 -notin $shaft -or 255 -notin $shaft -or
           !$bitmap.GetPixel(36,44).A -or !$bitmap.GetPixel(191,44).A){
            throw 'Dashed shaft or one of the two arrowheads was missing'
        }
        $halo=@(for($y=65;$y -lt 85;++$y){
            $pixel=$bitmap.GetPixel(100,$y)
            if($pixel.A -gt 5) {
                if($pixel.R -lt 220 -or $pixel.G -gt 65) {throw 'Shape glow used the wrong color'}
                $pixel.A
            }
        }) | Sort-Object -Unique
        if(@($halo).Count -lt 6 -or $bitmap.GetPixel(100,100).ToArgb() -ne -14671840){
            throw 'Smooth shape glow did not fade or changed the fill'
        }
        $green=0
        for($y=147;$y -lt 211;++$y) {
            for($x=20;$x -lt 150;++$x){
                $pixel=$bitmap.GetPixel($x,$y)
                if($pixel.A -gt 5 -and $pixel.G -gt 180 -and $pixel.R -lt 105){++$green}
            }
        }
        if($green -lt 50){throw 'Smooth text glow used the wrong color'}
    }finally{$bitmap.Dispose()}
    $null=Run @('edit',$lineStyles,$lineStyles,'layer-select:2','vector-transform:0,1,-1,0,90,-8')
    if((Run @('layers',$lineStyles)).layers[1].object -ne "matrix:0,1,-1,0,90,-8:$dashedLine"){
        throw 'Rotation dropped either the stroke pattern or the arrowheads'
    }
    $bandedDash=Join-Path $root 'banded-dash.fw3edit'
    $null=Run @('new','296','170','00000000',$bandedDash,
        'vector-add:ink-style:2,35,100,FFFF2060,1,-1,1:shape:line:pixel:20:FFFFFFFF:32,60,256,60',
        'vector-add:ink-style:1,35,100,FF1A80FF,1,-1,1:shape:line:pixel:20:FFFFFFFF:32,120,256,120')
    if((Run @('sample',$bandedDash,'92','60')).argb -ne '00000000' -or
       (Run @('sample',$bandedDash,'92','120')).argb -ne '00000000' -or
       (Run @('sample',$bandedDash,'55','48')).argb -eq '00000000' -or
       (Run @('sample',$bandedDash,'55','132')).argb -eq '00000000') {
        throw 'Banded neon or shadow did not follow the dash pattern'
    }
    $rotatedGlow=Join-Path $root 'rotated-glow.fw3edit'
    $null=Run @('new','460','380','00000000',$rotatedGlow,
        'vector-add:matrix:0.70710678,0.70710678,-0.70710678,0.70710678,220,-100:ink-style:4,140,85,FF50E9FF,0,-1,0:shape:line:aa:18:FFFFFFFF:80,310,310,80')
    if((Run @('sample',$rotatedGlow,'220','175')).argb -ne 'FFFFFFFF' -or
       (Run @('sample',$rotatedGlow,'220','189')).argb -eq '00000000' -or
       (Run @('sample',$rotatedGlow,'220','250')).argb -ne '00000000') {
        throw 'Rotated line glow did not render completely inside its new bounds'
    }
    $fonts=(Run @('fonts')).fonts
    if('Segoe UI' -notin $fonts.name -or 'Consolas' -notin $fonts.name){throw 'Expected Windows fonts not listed'}
    $fontProject=Join-Path $root 'font.fw3edit'
    $fontImage=Join-Path $root 'font.png'
    $fontDefault=Join-Path $root 'font-default.png'
    $fontFallback=Join-Path $root 'font-fallback.png'
    $text='text:aa:32:FFFFFFFF:12,15:iiii iiii 한글'
    $null=Run @('new','330','100','00000000',$fontProject,"vector-add:font:Consolas:$text")
    if((Run @('layers',$fontProject)).layers[1].object -ne "font:Consolas:$text"){throw 'Custom family did not survive project reopen'}
    $null=Run @('edit',$fontProject,$fontImage)
    $null=Run @('new','330','100','00000000',$fontDefault,$text)
    if((Get-FileHash $fontImage).Hash -eq (Get-FileHash $fontDefault).Hash){throw 'Selecting a font did not change the glyphs'}
    $null=Run @('new','330','100','00000000',$fontFallback,"font:FW3%3AMissing%25Family:$text")
    if((Get-FileHash $fontFallback).Hash -ne (Get-FileHash $fontDefault).Hash){throw 'Missing family did not fall back to Segoe UI'}
    $null=Run @('edit',$fontProject,$fontProject,
        'vector-edit:matrix:1,0,0,1,5,0:font:Consolas:styled-text:aa:37:FFFFFFFF:12,15:2,1,0,00000000,0:Changed')
    if((Run @('layers',$fontProject)).layers[1].object -notmatch '^matrix:1,0,0,1,5,0:font:Consolas:styled-text:'){
        throw 'Text font, formatting and transform did not round-trip together'
    }
    $named=Join-Path $root 'named.fw3edit'
    $null=Run @('new','360','140','00000000',$named,
        'vector-add:shape:rect:aa:3:FFFF0000:2,4,30,30',
        'vector-add:shape:rect-fill:aa:3:FFFF0000:34,4,55,30',
        'vector-add:shape:ellipse:aa:3:FFFF0000:60,4,88,30',
        'vector-add:shape:ellipse-fill:aa:3:FFFF0000:92,4,119,30',
        'vector-add:styled-text:aa:50:00000000:10,75:0,0,0,00000000,2,170,40:Oh, My God')
    $namedLayers=(Run @('layers',$named)).layers
    if(($namedLayers.name -join '|') -notlike '*|사각형 1|사각형 2|원 1|원 2|텍스트 : Oh, My God' -or
       $namedLayers[5].object -notmatch ',2,170,40:Oh, My God$'){throw 'Auto names or effect settings did not round-trip'}
    $null=Run @('edit',$named,$named,
        'vector-edit:styled-text:aa:50:00000000:10,75:0,0,0,00000000,2,170,0:1234567890123456')
    $layer=(Run @('layers',$named)).layers[5]
    if($layer.name -ne '텍스트 : 123456789012...' -or $layer.object -notmatch ',2,170,0:'){
        throw 'Automatic text rename, ellipsis or independent effect opacity failed'
    }
    if((Run @('sample',$named,'20','106','0','6')).argb -ne '00000000'){
        throw 'Zero-opacity effect left visible pixels'
    }
    $null=Run @('edit',$named,$named,'layer-select:2','layer-duplicate','layer-select:7','layer-rename:Custom',
        'vector-edit:text:aa:17:FFFFFFFF:16,52:Renamed content')
    $namedLayers=(Run @('layers',$named)).layers
    if($namedLayers[2].name -ne '사각형 3' -or $namedLayers[6].name -ne 'Custom'){
        throw 'Duplicate shape numbering or manual name preservation failed'
    }
    $strokes=Join-Path $root 'fixed-strokes.fw3edit'
    $null=Run @('new','220','150','00000000',$strokes,
        'vector-add:shape:rect-fill:pixel:8:FF0011AA:20,24,44,64:FFFF0010',
        'vector-transform:3,0,0,0.5,0,0',
        'vector-add:shape:ellipse:pixel:8:FF22CC10:25,28,65,90',
        'vector-transform:1.8,0,0,0.5,38,75',
        'vector-add:shape:line:pixel:8:FFFFAA00:8,16,50,16',
        'vector-transform:2,0,0,0.5,20,42')
    function StrokeWidth([int]$layer,[int]$x,[int]$y,[bool]$horizontal,[string]$color) {
        $count=0
        foreach($delta in -10..10) {
            $sx=$x; $sy=$y
            if($horizontal){$sx+=$delta}else{$sy+=$delta}
            if((Run @('sample',$strokes,"$sx","$sy",'0',"$layer")).argb -eq $color){++$count}
        }
        $count
    }
    if((StrokeWidth 2 84 12 $false 'FFFF0010') -ne 8 -or
       (StrokeWidth 2 60 22 $true 'FFFF0010') -ne 8 -or
       (StrokeWidth 3 119 89 $false 'FF22CC10') -ne 8 -or
       (StrokeWidth 4 76 50 $false 'FFFFAA00') -ne 8){
        throw 'Anisotropic transform changed the stroke width'
    }
    $paragraph=Join-Path $root 'paragraph.fw3edit'
    $null=Run @('new','420','260','00000000',$paragraph,
        'vector-add:font:Segoe UI:paragraph:right,150,4:text:aa:36:FFFFFFFF:25,20:Longest line\nShort')
    if((Run @('layers',$paragraph)).layers[-1].object -notmatch 'paragraph:right,150,4'){
        throw 'Paragraph options did not survive save and reopen'
    }
    $null=Run @('new','150','100','00000000',$brush,'stabilize:80:stroke:3:FFFFFFFF:10,20;40,25;55,18;70,21')
    if((Run @('sample',$brush,'70','21')).argb -ne 'FFFFFFFF'){throw 'Stabilized stroke lost its endpoint'}
    $colorStops=Join-Path $root 'color-stops.fw3edit'
    $null=Run @('new','101','9','00000000',$colorStops,
        'gradient:linear:FFFF0000:FF0000FF:0,0,100,0:25=FF00AA00,50=8000FF00')
    if((Run @('sample',$colorStops,'50','4')).argb -ne '8000FF00'){throw 'Wrong intermediate gradient alpha or color'}
    'Drawing, fills, gradients, editable vectors, paragraph options, stabilization, fonts and rasterization passed.'
}finally{
    foreach($file in Get-ChildItem -LiteralPath $root -File){Remove-Item -LiteralPath $file.FullName}
    Remove-Item -LiteralPath $root
}
