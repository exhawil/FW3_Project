param([string]$Executable = (Join-Path $PSScriptRoot '../build/Release/fw3imgedit.exe'))
$ErrorActionPreference = 'Stop'
$Executable = (Resolve-Path $Executable).Path
$root = Join-Path ([IO.Path]::GetTempPath()) ('fw3-layer-test-' + [guid]::NewGuid())
New-Item -ItemType Directory $root | Out-Null

function Run([string[]] $argv) {
    $result = & $Executable @argv
    if ($LASTEXITCODE) { throw "fw3imgedit returned $LASTEXITCODE ($argv)" }
    $result | ConvertFrom-Json
}
function Assert($condition, [string] $message) {
    if (-not $condition) { throw $message }
}
function ColorAt([string]$file, [int]$x, [int]$y, [string]$expected, [int]$layer=0) {
    $cmd = @('sample', $file, "$x", "$y")
    if ($layer) { $cmd += @('0', "$layer") }
    $color = (Run $cmd).argb
    Assert ($color -eq $expected) "Sample ($x,$y) on layer $layer was $color. Expected $expected."
}

try {
    $doc = Join-Path $root 'layers.fw3edit'
    $saved = Join-Path $root 'saved.fw3edit'
    $flat = Join-Path $root 'flatten.png'
    $edge=Join-Path $root 'edge.fw3edit'
    # Corner contact connects colors, a transparent gap separates matching colors.
    $null=Run @('new','32','24','00000000',$edge,'layer-add:Islands',
        'select-rect:replace:2,2,5,5','fill:FFFF0000','select-rect:replace:7,7,5,5','fill:FF0000FF',
        'select-rect:replace:13,7,5,5','fill:FFFF0000','select-clear')
    $null=Run @('edit',$edge,$saved,'select-alpha:replace:1,3,3','invert')
    ColorAt $saved 3 3 'FF00FFFF'
    ColorAt $saved 9 9 'FFFFFF00'
    ColorAt $saved 13 9 'FFFF0000'
    $null=Run @('edit',$edge,$saved,'select-alpha:replace:1,14,9','move:5,0')
    ColorAt $saved 3 3 'FFFF0000'
    ColorAt $saved 14 9 '00000000'
    ColorAt $saved 19 9 'FFFF0000'
    $null=Run @('new','32','24','FF112233',$edge,'select-rect:replace:4,5,10,9','fill:FFFF2200','move:-9,0')
    ColorAt $edge 0 6 'FFFF2200'
    $null=Run @('edit',$edge,$edge,'move:9,0')
    ColorAt $edge 4 6 'FFFF2200'
    ColorAt $edge 0 6 'FF112233'
    $null=Run @('new','32','24','FF112233',$edge,'move:40,0')
    ColorAt $edge 0 6 '00000000'
    $null=Run @('edit',$edge,$edge,'move:-40,0')
    ColorAt $edge 31 23 'FF112233'
    $null=Run @('new','16','12','FF101010',$edge,'vector-add:shape:rect-fill:pixel:1:FFFF0000:1,1,8,8',
        'select-rect:replace:2,2,2,2','mask-set','vector-transform:1,0,0,1,-5,0')
    ColorAt $edge 2 2 'FF101010'
    $null=Run @('edit',$edge,$edge,'vector-transform:1,0,0,1,5,0')
    ColorAt $edge 2 2 'FFFF0000'
    ColorAt $edge 4 4 'FF101010'
    $null = Run @('new','64','48','FF102030',$doc,'layer-add:보라','layer-opacity:50',
        'stroke:8:FFFF0000:10,10;40,10','layer-add:초록','select-ellipse:replace:20,20,20,20',
        'stroke:50:FF00FF00:30,30','select-clear','layer-mode:screen')
    $list = Run @('layers',$doc)
    Assert ($list.layers.Count -eq 3 -and $list.layers[1].name -eq '보라' -and $list.layers[1].opacity -eq 50 -and
        $list.layers[2].blend -eq 'screen' -and $list.active -eq 3) 'Layer properties did not round-trip'
    ColorAt $doc 24 10 'FF881018'
    ColorAt $doc 30 30 'FF10FF30'
    ColorAt $doc 20 20 'FF102030'
    ColorAt $doc 30 30 'FF00FF00' 3
    $visibility=Join-Path $root 'layer-visibility.fw3edit'
    $null=Run @('new','8','8','FF112233',$visibility,'layer-add:Center','stroke:1:FF00AA66:4,4','layer-visible:0',
        'layer-add:Top','fill:FFBB2211','layer-lock:1','layer-select:2','layer-show-only')
    $list=Run @('layers',$visibility)
    Assert ($list.active -eq 2 -and !$list.layers[0].visible -and $list.layers[1].visible -and
        !$list.layers[2].visible -and $list.layers[2].locked) 'Active-only visibility did not preserve selection or lock state.'
    ColorAt $visibility 4 4 'FF00AA66'
    ColorAt $visibility 0 0 '00000000'
    $null=Run @('edit',$visibility,$visibility,'layer-show-all')
    Assert ((Run @('layers',$visibility)).layers.visible -notcontains $false) 'Show-all left a hidden layer.'
    ColorAt $visibility 0 0 'FFBB2211'
    $null = Run @('edit',$doc,$saved)
    Assert ((Get-FileHash $doc).Hash -eq (Get-FileHash $saved).Hash) 'Project round-trip altered bytes'

    $null = Run @('edit',$doc,$saved,'layer-select:3','select-ellipse:replace:20,20,20,20',
        'move:15,0','layer-duplicate','layer-down','layer-visible:0')
    $list = Run @('layers',$saved)
    Assert ($list.layers.Count -eq 4 -and $list.active -eq 3 -and !$list.layers[2].visible) 'Layer reorder or visibility failed'
    ColorAt $saved 25 30 'FF102030'
    ColorAt $saved 45 30 'FF10FF30'
    $copied=Join-Path $root 'selection-copy.fw3edit'
    $null=Run @('new','16','16','00000000',$copied,'layer-add:Source','fill:80FF2200',
        'select-rect:replace:4,0,7,16','mask-set','layer-lock:1','layer-add:Above','layer-select:2',
        'select-ellipse:replace:2,2,10,10','select-rect:subtract:6,6,2,2','layer-copy-selection:Cutout')
    $list=Run @('layers',$copied)
    Assert ($list.layers.Count -eq 4 -and $list.active -eq 3 -and $list.layers[1].locked -and
        $list.layers[2].name -eq 'Cutout' -and $list.layers[3].name -eq 'Above') 'Selection copy changed the source or stacking order'
    ColorAt $copied 6 4 '80FF2200' 3
    ColorAt $copied 6 6 '00000000' 3
    ColorAt $copied 3 6 '00000000' 3
    ColorAt $copied 2 2 '00000000' 3
    ColorAt $copied 6 6 '80FF2200' 2
    $rectangleCopy=Join-Path $root 'rectangle-copy.fw3edit'
    $null=Run @('edit',$copied,$rectangleCopy,'select-rect:replace:4,4,3,2','layer-copy-selection')
    ColorAt $rectangleCopy 6 4 '80FF2200' 4
    ColorAt $rectangleCopy 6 9 '00000000' 4
    $copyHash=(Get-FileHash $rectangleCopy).Hash
    & $Executable edit $copied $rectangleCopy 'select-rect:replace:6,6,2,2' 'layer-copy-selection' 2>$null | Out-Null
    Assert ($LASTEXITCODE -eq 2 -and (Get-FileHash $rectangleCopy).Hash -eq $copyHash) 'Copying a transparent hole changed the output'
    $cutSource=Join-Path $root 'cut-source.fw3edit'
    $cut=Join-Path $root 'cut-selection.fw3edit'
    $beforeCut=Join-Path $root 'before-cut.png'
    $afterCut=Join-Path $root 'after-cut.png'
    $null=Run @('new','16','16','FF324455',$cutSource,'layer-add:Source','fill:80FF2200',
        'layer-opacity:65','layer-mode:multiply','select-rect:replace:4,0,7,16','mask-set','mask-properties:55,1',
        'layer-add:Above','layer-select:2')
    $null=Run @('edit',$cutSource,$cut,'select-ellipse:replace:2,2,10,10','select-rect:subtract:6,6,2,2',
        'layer-cut-selection:Cutout')
    $null=Run @('edit',$cutSource,$beforeCut)
    $null=Run @('edit',$cut,$afterCut)
    Assert ((Get-FileHash $beforeCut).Hash -eq (Get-FileHash $afterCut).Hash) 'Cut to layer changed the composite'
    $list=Run @('layers',$cut)
    $top=$list.layers[2]
    Assert ($list.active -eq 3 -and $top.name -eq 'Cutout' -and $top.opacity -eq 65 -and
        $top.blend -eq 'multiply' -and $top.maskDensity -eq 55 -and $list.layers[3].name -eq 'Above') 'Cut layer settings or order were lost'
    ColorAt $cut 6 4 '00000000' 2
    ColorAt $cut 6 4 '80FF2200' 3
    ColorAt $cut 6 6 '80FF2200' 2
    ColorAt $cut 6 6 '00000000' 3
    $cutHash=(Get-FileHash $cut).Hash
    & $Executable edit $cutSource $cut 'layer-lock:1' 'select-all' 'layer-cut-selection' 2>$null | Out-Null
    Assert ($LASTEXITCODE -eq 2 -and (Get-FileHash $cut).Hash -eq $cutHash) 'Cut on a locked layer changed the output'
    $null=Run @('edit',$cutSource,$cut,'select-all','layer-cut-selection')
    ColorAt $cut 6 4 '00000000' 2
    ColorAt $cut 6 4 '80FF2200' 3
    $null=Run @('edit',$cut,$afterCut)
    Assert ((Get-FileHash $beforeCut).Hash -eq (Get-FileHash $afterCut).Hash) 'Whole-layer cut changed the composite'
    $null = Run @('edit',$saved,$flat,'layer-select:4','layer-visible:0')
    ColorAt $flat 45 30 'FF102030'
    $merged= Join-Path $root 'merged.fw3edit'
    $null = Run @('edit',$doc,$merged,'layer-select:2','layer-merge-down','layer-add','layer-delete')
    Assert ((Run @('layers',$merged)).layers.Count -eq 2) 'Merge and removal failed'
    ColorAt $merged 24 10 'FF881018'

    $blendMerge=Join-Path $root 'blend-merge.fw3edit'
    $blendBefore=Join-Path $root 'blend-before.png'
    $blendAfter=Join-Path $root 'blend-after.png'
    $null=Run @('new','16','12','00000000',$blendMerge,'stroke:3:FF446688:2,3',
        'layer-add:Lower','stroke:3:AA88BCDE:9,6;13,6','layer-mode:screen','layer-opacity:77',
        'layer-add:Upper','stroke:3:C0EDAA66:10,6;14,6','layer-mode:multiply',
        'select-rect:replace:10,5,4,3','mask-set')
    $null=Run @('edit',$blendMerge,$blendBefore)
    $null=Run @('edit',$blendMerge,$merged,'layer-merge-down')
    $list=Run @('layers',$merged)
    Assert ($list.layers.Count -eq 2 -and $list.layers[1].name -eq 'Lower' -and $list.layers[1].blend -eq 'normal') 'Blended merge did not produce a Normal raster.'
    $null=Run @('edit',$merged,$blendAfter)
    Assert ((Get-FileHash $blendBefore).Hash -eq (Get-FileHash $blendAfter).Hash) 'Blended merge changed the composite.'
    $null=Run @('edit',$blendMerge,$blendMerge,'layer-select:1','fill:FF102030','layer-select:3')
    $oldHash=(Get-FileHash $merged).Hash
    & $Executable edit $blendMerge $merged 'layer-merge-down' 2>$null | Out-Null
    Assert ($LASTEXITCODE -eq 2 -and (Get-FileHash $merged).Hash -eq $oldHash) 'Merged layers that still depend on an overlapping backdrop.'
    $null=Run @('edit',$blendMerge,$merged,'layer-select:1','layer-visible:0','layer-select:3','layer-merge-down')
    Assert ((Run @('layers',$merged)).layers.Count -eq 2) 'A hidden backdrop prevented merging.'

    $null=Run @('new','12','8','FF447799',$blendMerge,'layer-add:Opaque','fill:FF88BCDE',
        'layer-add:Tint','fill:C0EDAA66','layer-mode:multiply')
    foreach($setup in @(@(),@('layer-select:2','select-rect:replace:0,0,6,8','mask-set',
                              'layer-select:3','mask-set','select-clear'))) {
        $prepared=Join-Path $root 'blend-prepared.fw3edit'
        $null=Run (@('edit',$blendMerge,$prepared)+$setup)
        $null=Run @('edit',$prepared,$blendBefore)
        $null=Run @('edit',$prepared,$merged,'layer-merge-down')
        $list=Run @('layers',$merged)
        Assert ($list.layers.Count -eq 2 -and $list.layers[1].blend -eq 'normal' -and !$list.layers[1].mask) 'Opaque lower pixels did not allow the blend to bake.'
        $null=Run @('edit',$merged,$blendAfter)
        Assert ((Get-FileHash $blendBefore).Hash -eq (Get-FileHash $blendAfter).Hash) 'Baking the blend changed the composite.'
        ColorAt $merged 8 4 'FF447799' 1
    }
    $oldHash=(Get-FileHash $merged).Hash
    & $Executable edit $prepared $merged 'mask-remove' 'layer-merge-down' 2>$null | Out-Null
    Assert ($LASTEXITCODE -eq 2 -and (Get-FileHash $merged).Hash -eq $oldHash) 'Blended merge ignored a hole in the lower mask.'

    $ordered=Join-Path $root 'ordered.fw3edit'
    $null = Run @('new','8','8','FFFF0000',$ordered,'layer-add:Green','fill:FF00FF00',
        'layer-add:Blue','fill:FF0000FF','layer-add:Yellow','fill:FFFFFF00','layer-select:2','layer-move-to:4')
    $list=Run @('layers',$ordered)
    Assert ($list.active -eq 4 -and ($list.layers[1..3].name -join ',') -eq 'Blue,Yellow,Green') 'Move upwards reversed the crossed layers'
    ColorAt $ordered 2 2 'FF00FF00'
    $null = Run @('edit',$ordered,$saved,'layer-move-to:1')
    $list=Run @('layers',$saved)
    Assert ($list.active -eq 1 -and $list.layers[0].name -eq 'Green' -and $list.layers[3].name -eq 'Yellow') 'Move downwards chose the wrong layer'
    ColorAt $saved 2 2 'FFFFFF00'
    $hash=(Get-FileHash $saved).Hash
    & $Executable edit $ordered $saved 'layer-move-to:5' 2>$null | Out-Null
    Assert ($LASTEXITCODE -ne 0 -and (Get-FileHash $saved).Hash -eq $hash) 'An invalid destination changed output'

    $stack=Join-Path $root 'stack.fw3edit'
    $stamp=Join-Path $root 'stamp.fw3edit'
    $flattenedPng=Join-Path $root 'flattened-result.png'
    $null = Run @('new','23','17','40102030',$stack,'layer-add:Texture','fill:60804428',
        'select-ellipse:replace:2,2,19,14','mask-set','select-clear','layer-mode:screen','layer-opacity:73',
        'vector-add:shape:rect-fill:aa:2:80FF2200:1,1,11,9','layer-add:Hidden','fill:FFFFFFFF','layer-visible:0')
    $null = Run @('edit',$stack,$flattenedPng)
    $originalImage=(Get-FileHash $flattenedPng).Hash
    $null = Run @('edit',$stack,$saved,'layer-flatten')
    $list=Run @('layers',$saved)
    Assert ($list.layers.Count -eq 1 -and $list.active -eq 1 -and !$list.layers[0].mask -and !$list.layers[0].object) 'Flatten did not produce one raster layer'
    $null = Run @('edit',$saved,$flattenedPng)
    Assert ((Get-FileHash $flattenedPng).Hash -eq $originalImage) 'Flatten changed the composite'
    $null = Run @('edit',$stack,$stamp,'layer-stamp:Snapshot')
    $list=Run @('layers',$stamp)
    Assert ($list.active -eq 5 -and $list.layers[4].name -eq 'Snapshot' -and $list.layers[2].object -and
        $list.layers[1].mask -and @($list.layers[0..3] | Where-Object visible).Count -eq 0) 'Stamp did not preserve the source layers'
    $null = Run @('edit',$stamp,$flattenedPng)
    Assert ((Get-FileHash $flattenedPng).Hash -eq $originalImage) 'Stamp rendered its translucent sources twice'
    $null = Run @('new','6','6','FF102030',$stamp,'layer-stamp','fill:FFFF2200')
    ColorAt $stamp 2 2 'FF102030' 1
    ColorAt $stamp 2 2 'FFFF2200' 2
    & $Executable edit $stack $stamp 'layer-lock:1' 'layer-flatten' 2>$null | Out-Null
    Assert ($LASTEXITCODE -ne 0) 'Flatten discarded a locked layer'

    $blendDoc = Join-Path $root 'blend.fw3edit'
    $expected=@{darken='FF404080';lighten='FFC080C0';difference='FF804040';exclusion='FFA0807F';'hard-light'='FFA140C0';
        additive='FFFFC0FF';'color-dodge'='FFFFABFF';'color-burn'='FF010081';
        'soft-light'='FF6060C0';subtract='FF004040';divide='FF55FFFF'}
    foreach($mode in $expected.Keys) {
        $null = Run @('new','9','4','FF4080C0',$blendDoc,'layer-add:Top','fill:FFC04080',"layer-mode:$mode")
        Assert ((Run @('layers',$blendDoc)).layers[1].blend -eq $mode) "Blend mode $mode did not round-trip"
        ColorAt $blendDoc 1 1 $expected[$mode]
        ColorAt $blendDoc 8 1 $expected[$mode]
    }
    $null=Run @('new','9','1','FF0040FF',$blendDoc,'layer-add:Top','fill:FFFFFFFF','layer-mode:color-dodge')
    ColorAt $blendDoc 1 0 'FF00FFFF'
    $null=Run @('edit',$blendDoc,$blendDoc,'fill:FF000000','layer-mode:color-burn')
    ColorAt $blendDoc 1 0 'FF0000FF'
    $null=Run @('new','9','1','FF0040FF',$blendDoc,'layer-add:Top','fill:FF000000','layer-mode:divide')
    foreach($col in 1,8){ColorAt $blendDoc $col 0 'FF00FFFF'}
    $null=Run @('new','9','1','FF0010FF',$blendDoc,'layer-add:Top','fill:FFFFFFFF','layer-mode:soft-light')
    foreach($col in 1,8){ColorAt $blendDoc $col 0 'FF0035FF'}
    $maskedModes=@{'soft-light'='A0606DB3';subtract='A04D669A';divide='A05E8DC0'}
    foreach($mode in $maskedModes.Keys) {
        $null=Run @('new','11','4','804080C0',$blendDoc,'layer-add:Top','fill:80C04080',
            'select-rect:replace:1,1,9,2','mask-set','select-clear',"layer-properties:50,1,$($mode):Top")
        foreach($col in 2,9){ColorAt $blendDoc $col 1 $maskedModes[$mode]}
        ColorAt $blendDoc 0 1 '804080C0'
        $null=Run @('edit',$blendDoc,$blendDoc,'layer-merge-down')
        ColorAt $blendDoc 9 1 $maskedModes[$mode]
        ColorAt $blendDoc 10 1 '804080C0'
    }
    $null = Run @('new','4','4','804080C0',$blendDoc,'layer-add:Top','fill:80C04080',
        'select-rect:replace:1,1,2,2','mask-set','layer-properties:50,1,hard-light:Top')
    ColorAt $blendDoc 1 1 'A06D66B3'
    ColorAt $blendDoc 0 0 '804080C0'
    $null = Run @('new','4','4','00000000',$blendDoc,'layer-add:Top','fill:80C04080','layer-mode:difference')
    ColorAt $blendDoc 1 1 '80C04080'
    $null=Run @('new','9','3','00000000',$blendDoc,
        'shape:rect-fill:pixel:1:FF4080C0:0,1,9,2','shape:rect-fill:pixel:1:804080C0:0,2,9,3',
        'layer-add:Paint','fill:80C04080','select-rect:replace:2,0,7,3',
        'mask-set','mask-properties:53,1','layer-opacity:65','layer-mode:overlay')
    ColorAt $blendDoc 1 2 '93556FB8'
    foreach($column in 5,8) {
        ColorAt $blendDoc $column 0 '53C04080'
        ColorAt $blendDoc $column 1 'FF4A6BC0'
        ColorAt $blendDoc $column 2 'A96761B0'
    }
    # Compare the last pixel of an odd-width row with the vectorized interior.
    foreach ($case in @(@('01C04080','FF4180C0'),@('80C04080','FF8060A0'),@('FEC04080','FFBF4080'))) {
        $null = Run @('new','9','2','FF4080C0',$blendDoc,'layer-add:Top',"fill:$($case[0])")
        ColorAt $blendDoc 0 0 $case[1]
        ColorAt $blendDoc 7 1 $case[1]
        ColorAt $blendDoc 8 1 $case[1]
    }

    $locked = Join-Path $root 'locked.fw3edit'
    $null = Run @('new','16','16','FF102030',$locked,'layer-lock:1')
    Assert ((Run @('layers',$locked)).layers[0].locked) 'Raster lock did not round-trip'
    foreach ($operation in 'stroke:4:FFFFFFFF:5,5','fill:FFFFFFFF','clear-pixels','move:2,3','invert','mask-set','layer-delete') {
        & $Executable edit $locked $saved $operation 2>$null | Out-Null
        Assert ($LASTEXITCODE -ne 0) "Locked raster accepted $operation"
    }
    & $Executable edit $locked $saved 'select-all' 'pixels-quality:1,0,0,1,1,0' 2>$null | Out-Null
    Assert ($LASTEXITCODE -ne 0) 'Locked raster accepted a pixel transform'
    $null = Run @('edit',$locked,$saved,'select-all','bounds-transform:1,0,0,1,1,0',
        'canvas:20x20:top-left','layer-duplicate','fill:FFFF0000')
    $list = Run @('layers',$saved)
    Assert ($list.layers[0].locked -and !$list.layers[1].locked) 'Copy should remain editable'
    ColorAt $saved 5 5 'FF102030' 1
    ColorAt $saved 5 5 'FFFF0000' 2
    & $Executable edit $saved $merged 'layer-merge-down' 2>$null | Out-Null
    Assert ($LASTEXITCODE -ne 0) 'Merging changed a locked lower layer'
    $null = Run @('edit',$locked,$saved,'layer-lock:0','fill:FFFF0000')
    ColorAt $saved 5 5 'FFFF0000'

    $mirror = Join-Path $root 'mirror.fw3edit'
    $null = Run @('new','20','16','FF102030',$mirror,'shape:rect-fill:pixel:1:FF1122BB:1,1,4,4',
        'layer-add:Mark','shape:rect-fill:pixel:1:FFFF2200:2,3,8,9','select-rect:replace:2,3,3,4','mask-set')
    $null = Run @('edit',$mirror,$saved,'layer-flip-x')
    ColorAt $saved 2 3 'FF1122BB'
    ColorAt $saved 17 3 'FFFF2200'
    ColorAt $saved 13 3 'FF102030'
    $null = Run @('edit',$mirror,$saved,'layer-flip-y')
    ColorAt $saved 2 12 'FFFF2200'
    ColorAt $saved 2 7 'FF102030'
    $null = Run @('edit',$mirror,$saved,'layer-rotate-180')
    ColorAt $saved 17 12 'FFFF2200'
    $null = Run @('edit',$saved,$merged,'layer-rotate-180')
    Assert ((Get-FileHash $mirror).Hash -eq (Get-FileHash $merged).Hash) 'Double 180 changed the raster project'
    & $Executable edit $mirror $saved 'layer-lock:1' 'layer-flip-x' 2>$null | Out-Null
    Assert ($LASTEXITCODE -ne 0) 'Locked layers accepted a flip'

    $null = Run @('new','20','16','FF102030',$mirror,
        'vector-add:shape:rect-fill:pixel:1:FFFF2200:2,3,8,9','select-ellipse:replace:2,3,4,6','mask-set',
        'layer-flip-x')
    $list = Run @('layers',$mirror)
    Assert ($list.layers[1].object.StartsWith('matrix:-1,0,0,1,20,0:shape:') -and $list.layers[1].mask) 'Vector lost its editable geometry or mask'
    ColorAt $mirror 16 5 'FFFF2200'
    ColorAt $mirror 12 8 'FF102030'
    $null = Run @('edit',$mirror,$saved,'vector-edit:shape:rect-fill:pixel:1:FF22FF44:2,3,8,9')
    ColorAt $saved 16 5 'FF22FF44'

    $bitmap=Join-Path $root 'asymmetric.png'
    $null = Run @('new','4','3','FF801100',$bitmap,'stroke:1:FF00AA00:0,0','stroke:1:FF0022AA:2,1')
    $null = Run @('new','20','16','FF102030',$mirror,"paste-file:object:2,3:$bitmap",'layer-rotate-180')
    Assert ((Run @('layers',$mirror)).layers[1].object.EndsWith('bitmap:4x3')) 'Reflected bitmap lost its source object'
    ColorAt $mirror 17 12 'FF00AA00'
    ColorAt $mirror 14 10 'FF801100'
    $null = Run @('new','20','16','FF102030',$mirror,"paste-file:object:-2,-1:$bitmap",'layer-flip-x','layer-flip-y')
    ColorAt $mirror 19 15 'FF0022AA'
    ColorAt $mirror 18 14 'FF801100'
    ColorAt $mirror 17 15 'FF102030'

    $null = Run @('new','16','16','00000000',$locked,
        'vector-add:shape:rect-fill:pixel:2:FFFF0000:2,2,8,8','mask-set','layer-lock:1')
    $list = Run @('layers',$locked)
    Assert ($list.layers[1].locked -and $list.layers[1].mask -and $list.layers[1].object) 'Masked vector lock did not round-trip'
    foreach ($operation in 'vector-transform:1,0,0,1,2,2','vector-edit:shape:rect-fill:pixel:2:FF0000FF:2,2,8,8',
        'layer-rasterize','mask-remove','layer-delete') {
        & $Executable edit $locked $saved $operation 2>$null | Out-Null
        Assert ($LASTEXITCODE -ne 0) "Locked vector accepted $operation"
    }
    $null = Run @('edit',$locked,$saved,'canvas:20x20:bottom-right')
    ColorAt $saved 8 8 'FFFF0000'
    Assert ((Run @('layers',$saved)).layers[1].locked) 'Canvas resize lost the vector lock'

    $alignSource=Join-Path $root 'align-source.fw3edit'
    $aligned=Join-Path $root 'aligned.fw3edit'
    $null=Run @('new','20','16','00000000',$alignSource,'select-rect:replace:3,2,4,4','fill:FF22CC66',
        'select-rect:replace:3,2,2,4','mask-set')
    $null=Run @('edit',$alignSource,$aligned,'select-ellipse:replace:8,6,8,8','layer-align:right','layer-align:bottom')
    ColorAt $aligned 3 2 '00000000' 1
    ColorAt $aligned 12 10 'FF22CC66'
    ColorAt $aligned 14 10 '00000000'
    ColorAt $aligned 14 10 'FF22CC66' 1
    $null=Run @('edit',$alignSource,$aligned,'layer-align:center')
    ColorAt $aligned 8 6 'FF22CC66'
    ColorAt $aligned 10 6 '00000000'
    $null=Run @('edit',$aligned,$saved,'layer-align:center')
    Assert ((Get-FileHash $aligned).Hash -eq (Get-FileHash $saved).Hash) 'Already aligned layer changed'
    $null=Run @('new','20','16','00000000',$aligned,'vector-add:shape:rect-fill:pixel:1:FFAA3399:2,2,6,6',
        'vector-transform:1,0,0,1,-20,-10','layer-align:center')
    ColorAt $aligned 10 8 'FFAA3399'
    Assert ((Run @('layers',$aligned)).layers[1].object -match ':shape:rect-fill:') 'Alignment flattened a vector'
    & $Executable edit $alignSource $saved 'layer-lock:1' 'layer-align:left' 2>$null | Out-Null
    Assert ($LASTEXITCODE -eq 2) 'Alignment moved a locked layer'

    $sparseMask=Join-Path $root 'sparse-mask.fw3edit'
    $null=Run @('new','1024','640','00112233',$sparseMask,'select-rect:replace:16,64,64,24','fill:FFFFAA00','mask-set')
    $null=Run @('edit',$sparseMask,$saved,'layer-align:center')
    ColorAt $saved 480 308 'FFFFAA00'
    ColorAt $saved 200 80 '00000000'
    ColorAt $saved 500 260 '00112233' 1
    $null=Run @('edit',$saved,$aligned,'mask-invert')
    ColorAt $aligned 480 308 '00000000'
    ColorAt $aligned 500 260 '00112233' 1

    $move = Join-Path $root 'move.fw3edit'
    $scaled=Join-Path $root 'masked-scale.fw3edit'
    $null=Run @('new','16','12','00000000',$scaled,'select-rect:replace:1,1,3,3','fill:FF123456',
        'select-rect:subtract:2,2,1,1','pixels-transform:2,0,0,2,4,0')
    ColorAt $scaled 1 1 '00000000'
    ColorAt $scaled 2 2 'FF123456'
    ColorAt $scaled 6 2 'FF123456'
    ColorAt $scaled 8 4 '00000000'
    $null=Run @('edit',$scaled,$saved,'select-rect:replace:13,9,2,2','pixels-transform:0.9,0,0,0.9,0,0')
    ColorAt $saved 2 2 'FF123456'
    ColorAt $saved 6 2 'FF123456'
    $null = Run @('new','8','6','800000FF',$move,'select-rect:replace:1,1,4,3','clear-pixels',
        'select-rect:replace:2,1,3,3','fill:80FF0000','select-rect:replace:1,1,4,3','pixels-quality:1,0,0,1,2,0')
    ColorAt $move 2 2 '00000000'
    ColorAt $move 3 2 '00000000'
    ColorAt $move 4 2 '80FF0000'
    ColorAt $move 5 2 'C0AA0055'
    ColorAt $move 7 2 '800000FF'

    $items = Join-Path $root 'disjoint.png'
    $selected = Join-Path $root 'selected.png'
    $null=Run @('new','16','12','FFFFFFFF',$selected,'select-all','select-invert',
        'select-rect:add:4,3,5,4','clear-pixels')
    ColorAt $selected 4 3 '00000000'
    ColorAt $selected 1 1 'FFFFFFFF'
    $null=Run @('new','16','12','FFFFFFFF',$selected,'select-rect:replace:0,0,6,12','select-invert','clear-pixels')
    ColorAt $selected 5 6 'FFFFFFFF'
    ColorAt $selected 6 6 '00000000'
    $null=Run @('new','16','12','FFFFFFFF',$selected,'select-rect:replace:6,0,3,12','select-invert','clear-pixels')
    ColorAt $selected 1 6 '00000000'
    ColorAt $selected 7 6 'FFFFFFFF'
    ColorAt $selected 14 6 '00000000'
    $null=Run @('new','16','12','FFFFFFFF',$selected,'select-rect:replace:0,0,8,6',
        'select-rect:add:8,0,8,6','select-rect:subtract:0,0,4,6',
        'select-rect:xor:12,0,4,6','clear-pixels')
    ColorAt $selected 1 2 'FFFFFFFF'
    ColorAt $selected 4 2 '00000000'
    ColorAt $selected 11 2 '00000000'
    ColorAt $selected 12 2 'FFFFFFFF'
    $null=Run @('new','16','12','FFFFFFFF',$selected,'select-rect:replace:0,0,10,8',
        'select-rect:xor:6,4,10,8','clear-pixels')
    ColorAt $selected 1 1 '00000000'
    ColorAt $selected 7 5 'FFFFFFFF'
    ColorAt $selected 13 10 '00000000'
    ColorAt $selected 13 1 'FFFFFFFF'
    $null=Run @('new','30','20','FF112233',$selected,'select-ellipse:replace:2,3,13,13',
        'select-rect:subtract:23,0,4,4','select-rect:intersect:0,0,18,19',
        'select-ellipse:xor:9,3,13,13','mask-set')
    ColorAt $selected 6 9 'FF112233'
    ColorAt $selected 11 9 '00000000'
    ColorAt $selected 19 9 'FF112233'
    ColorAt $selected 27 9 '00000000'
    $null=Run @('new','30','20','FF112233',$selected,'select-ellipse:replace:2,3,13,13',
        'select-ellipse:intersect:9,3,13,13','mask-set')
    ColorAt $selected 6 9 '00000000'
    ColorAt $selected 11 9 'FF112233'
    ColorAt $selected 19 9 '00000000'
    $null = Run @('new','24','12','00000000',$items,'stroke:1:FFFF0000:3,4;7,4','stroke:1:FFFF0000:15,4;19,4')
    $null = Run @('edit',$items,$selected,'select-wand:replace:3,4,0,0,1','clear-pixels')
    ColorAt $selected 3 4 '00000000'
    ColorAt $selected 15 4 'FFFF0000'
    $null = Run @('edit',$items,$selected,'select-wand:replace:3,4,0,1,1','clear-pixels')
    ColorAt $selected 15 4 '00000000'
    $null = Run @('new','24','12','FF112233',$selected,'select-lasso:replace:1,1;19,1;19,10;1,10',
        'select-rect:subtract:3,3,3,3','select-rect:intersect:0,0,12,12','clear-pixels')
    ColorAt $selected 1 1 '00000000'
    ColorAt $selected 4 4 'FF112233'
    ColorAt $selected 14 4 'FF112233'

    $null = Run @('new','16','16','FF000000',$selected,'select-rect:replace:4,4,4,4','select-grow:2','fill:FFFFFFFF')
    ColorAt $selected 2 4 'FFFFFFFF'
    ColorAt $selected 3 3 'FFFFFFFF'
    ColorAt $selected 2 2 'FF000000'
    ColorAt $selected 8 8 'FFFFFFFF'
    $null = Run @('new','16','16','FF000000',$selected,'select-rect:replace:0,0,12,12',
        'select-rect:subtract:5,5,1,1','select-shrink:2','fill:FFFFFFFF')
    ColorAt $selected 0 4 'FF000000'
    ColorAt $selected 2 4 'FFFFFFFF'
    ColorAt $selected 4 4 'FF000000'
    ColorAt $selected 3 3 'FFFFFFFF'
    ColorAt $selected 8 8 'FFFFFFFF'
    $null = Run @('new','16','16','FF000000',$selected,'select-ellipse:replace:4,4,8,8',
        'select-grow:256','fill:FFFFFFFF')
    ColorAt $selected 0 0 'FFFFFFFF'
    ColorAt $selected 15 15 'FFFFFFFF'
    foreach($radius in 254,255,256) {
        $null=Run @('new','600','20','FF000000',$selected,'select-rect:replace:280,9,1,1',
            'select-rect:add:282,13,1,1',"select-grow:$radius",'fill:FFFFFFFF')
        ColorAt $selected (280-$radius) 9 'FFFFFFFF'
        ColorAt $selected (279-$radius) 9 'FF000000'
    }
    $hash = (Get-FileHash $selected).Hash
    & $Executable edit $items $selected 'select-rect:replace:2,2,3,3' 'select-shrink:2' 'clear-pixels' 2>$null | Out-Null
    Assert ($LASTEXITCODE -ne 0 -and (Get-FileHash $selected).Hash -eq $hash) 'Empty shrink changed the output'

    $null = Run @('new','16','16','FF000000',$selected,'select-rect:replace:4,4,8,8',
        'select-border:4','fill:FFFFFFFF')
    ColorAt $selected 2 7 'FFFFFFFF'
    ColorAt $selected 5 7 'FFFFFFFF'
    ColorAt $selected 6 7 'FF000000'
    ColorAt $selected 2 2 'FF000000'
    $null = Run @('new','16','16','FF000000',$selected,'select-all','select-border:1','fill:FFFFFFFF')
    ColorAt $selected 0 0 'FFFFFFFF'
    ColorAt $selected 15 15 'FFFFFFFF'
    ColorAt $selected 1 1 'FF000000'
    $null = Run @('new','16','16','FF000000',$selected,'select-rect:replace:1,1,14,14',
        'select-rect:subtract:6,6,4,4','select-border:3','fill:FFFFFFFF')
    ColorAt $selected 6 7 'FFFFFFFF'
    ColorAt $selected 7 7 'FF000000'
    ColorAt $selected 0 7 'FFFFFFFF'
    ColorAt $selected 2 7 'FFFFFFFF'
    $hash=(Get-FileHash $selected).Hash
    foreach($commands in @(@('select-border:4'),@('select-all','select-border:257'))) {
        & $Executable edit $items $selected @commands 2>$null | Out-Null
        Assert ($LASTEXITCODE -ne 0 -and (Get-FileHash $selected).Hash -eq $hash) 'Invalid selection border changed the output'
    }
    $null = Run @('new','16','12','FF000000',$selected,'select-rect:replace:2,2,12,8',
        'select-round:256','fill:FFFFFFFF')
    ColorAt $selected 2 2 'FF000000'
    ColorAt $selected 8 2 'FFFFFFFF'
    ColorAt $selected 2 6 'FFFFFFFF'
    ColorAt $selected 13 6 'FFFFFFFF'
    ColorAt $selected 8 9 'FFFFFFFF'
    ColorAt $selected 8 10 'FF000000'
    $null = Run @('new','24','16','FF000000',$selected,'select-rect:replace:3,3,10,10',
        'select-rect:add:13,7,4,1','select-round:3','fill:FFFFFFFF')
    ColorAt $selected 3 3 'FF000000'
    ColorAt $selected 8 3 'FFFFFFFF'
    ColorAt $selected 8 8 'FFFFFFFF'
    ColorAt $selected 16 7 'FF000000'
    $hash=(Get-FileHash $selected).Hash
    & $Executable edit $items $selected 'select-rect:replace:2,2,1,1' 'select-rect:add:5,5,1,1' 'select-round:2' 2>$null | Out-Null
    Assert ($LASTEXITCODE -ne 0 -and (Get-FileHash $selected).Hash -eq $hash) 'Empty rounded selection changed the output'

    $null = Run @('new','24','16','FF000000',$selected,'select-rect:replace:2,2,20,12',
        'select-rect:subtract:6,5,3,4','select-rect:subtract:13,4,4,6','select-rect:subtract:14,2,1,3',
        'select-fill-holes','fill:FFFFFFFF')
    ColorAt $selected 7 6 'FFFFFFFF'
    ColorAt $selected 15 7 'FF000000'
    ColorAt $selected 14 2 'FF000000'
    ColorAt $selected 1 5 'FF000000'
    $null = Run @('new','12','12','FF000000',$selected,'select-rect:replace:2,2,8,8',
        'select-rect:subtract:2,2,1,1','select-rect:subtract:3,3,1,1','select-fill-holes','fill:FFFFFFFF')
    ColorAt $selected 2 2 'FF000000'
    ColorAt $selected 3 3 'FFFFFFFF'
    $hash=(Get-FileHash $selected).Hash
    & $Executable edit $items $selected 'select-fill-holes' 2>$null | Out-Null
    Assert ($LASTEXITCODE -ne 0 -and (Get-FileHash $selected).Hash -eq $hash) 'Fill holes without a selection changed the output'

    $null = Run @('new','11','4','FF101010',$selected,'stroke:1:FFFF0000:2,1',
        'stroke:1:FF00FF00:3,1','stroke:1:FF0000FF:4,1','stroke:1:FFFF0000:10,1',
        'select-luma:replace:54,54,0','fill:FFFFFFFF')
    ColorAt $selected 2 1 'FFFFFFFF'
    ColorAt $selected 3 1 'FF00FF00'
    ColorAt $selected 4 1 'FF0000FF'
    ColorAt $selected 10 1 'FFFFFFFF'
    $luma=Join-Path $root 'luma.fw3edit'
    $null = Run @('new','12','8','FFCCCCCC',$luma,'layer-add:Top',
        'shape:rect-fill:pixel:1:FF303030:0,0,7,8','select-rect:replace:3,0,4,8','mask-set','select-clear')
    $null = Run @('edit',$luma,$saved,'select-luma:replace:48,48,0','fill:FF00AA33')
    ColorAt $saved 1 4 'FF303030' 2
    ColorAt $saved 4 4 'FF00AA33' 2
    ColorAt $saved 9 4 '00000000' 2
    $null = Run @('edit',$luma,$saved,'select-rect:replace:0,0,9,8','select-luma:intersect:204,204,1','fill:FF00AA33')
    ColorAt $saved 1 4 'FF00AA33' 2
    ColorAt $saved 4 4 'FF303030' 2
    ColorAt $saved 8 4 'FF00AA33' 2
    ColorAt $saved 10 4 '00000000' 2
    $hash=(Get-FileHash $saved).Hash
    & $Executable edit $luma $saved 'select-luma:replace:250,10,1' 2>$null | Out-Null
    Assert ($LASTEXITCODE -ne 0 -and (Get-FileHash $saved).Hash -eq $hash) 'Reversed brightness range changed the output'

    $feather=Join-Path $root 'feather.fw3edit'
    $null=Run @('new','9','9','FF335577',$feather,'select-rect:replace:4,4,1,1',
        'mask-set','select-rect:replace:0,0,1,1','mask-feather:1')
    ColorAt $feather 4 4 '40335577'
    ColorAt $feather 3 4 '20335577'
    ColorAt $feather 3 3 '10335577'
    ColorAt $feather 2 4 '00000000'
    ColorAt $feather 2 4 'FF335577' 1
    $null=Run @('edit',$feather,$saved,'mask-feather:0')
    Assert ((Get-FileHash $feather).Hash -eq (Get-FileHash $saved).Hash) 'Zero feather changed the project'
    foreach($radius in 0,1,64) {
        $fixture=@('new','259','133','80335577',$feather,'select-ellipse:replace:0,0,222,131','select-rect:subtract:90,14,51,78')
        $null=Run ($fixture+@('mask-set',"mask-feather:$radius",'mask-invert'))
        $fixture[4]=$saved
        $null=Run ($fixture+@("mask-from-selection:$radius,invert"))
        Assert ((Get-FileHash $feather).Hash -eq (Get-FileHash $saved).Hash) "Selection mask differs at radius $radius"
    }
    $null=Run @('new','9','9','FF335577',$feather,'select-rect:replace:0,0,1,1','mask-from-selection:1')
    ColorAt $feather 0 0 '8F335577'
    ColorAt $feather 1 1 '10335577'
    ColorAt $feather 3 3 'FF335577' 1
    $original=(Get-FileHash $feather).Hash
    foreach($invalid in 'mask-from-selection:65','mask-from-selection:1,wrong','mask-keep-alpha:pencil:FFFFFF:1,1') {
        & $Executable edit $feather $feather select-rect:replace:1,1,2,2 $invalid 2>$null | Out-Null
        Assert ($LASTEXITCODE -ne 0 -and (Get-FileHash $feather).Hash -eq $original) "Accepted $invalid"
    }
    & $Executable edit $feather $feather mask-from-selection:0 2>$null | Out-Null
    Assert ($LASTEXITCODE -ne 0) 'Created a selection mask without a selection'
    & $Executable edit $feather $feather select-rect:replace:1,1,2,2 layer-lock:1 mask-from-selection:1 2>$null | Out-Null
    Assert ($LASTEXITCODE -ne 0) 'Replaced locked mask'
    $null=Run @('new','3','2','FFAABBCC',$feather,'mask-set','mask-feather:64')
    ColorAt $feather 0 0 'FFAABBCC'
    ColorAt $feather 2 1 'FFAABBCC'
    $null=Run @('new','16','16','00000000',$feather,
        'vector-add:shape:rect-fill:pixel:1:FF4488CC:2,2,13,13','select-rect:replace:5,5,7,7','mask-set','mask-feather:1')
    Assert ((Run @('layers',$feather)).layers[1].object -match '^shape:') 'Feathering rasterized the vector layer'
    ColorAt $feather 4 8 '404488CC'
    $hash=(Get-FileHash $feather).Hash
    & $Executable edit $feather $feather 'mask-feather:65' 2>$null | Out-Null
    Assert ($LASTEXITCODE -ne 0 -and (Get-FileHash $feather).Hash -eq $hash) 'Out-of-range feather changed the project'

    $maskProps=Join-Path $root 'mask-properties.fw3edit'
    $null=Run @('new','12','8','FF224466',$maskProps,'select-rect:replace:2,2,4,4','mask-set','mask-properties:50,1')
    ColorAt $maskProps 0 0 '7F224466'
    ColorAt $maskProps 3 3 'FF224466'
    $state=(Run @('layers',$maskProps)).layers[0]
    Assert ($state.mask -and $state.maskEnabled -and $state.maskDensity -eq 50) 'Mask settings did not round-trip'
    $null=Run @('edit',$maskProps,$saved,'mask-properties:50,0')
    $state=(Run @('layers',$saved)).layers[0]
    Assert ($state.mask -and !$state.maskEnabled -and $state.maskDensity -eq 50) 'Disabled mask was not retained'
    ColorAt $saved 0 0 'FF224466'
    $null=Run @('edit',$saved,$saved,'mask-properties:100,1')
    ColorAt $saved 0 0 '00000000'
    ColorAt $saved 3 3 'FF224466'
    $null=Run @('edit',$maskProps,$saved,'mask-apply')
    ColorAt $saved 0 0 '7F224466'
    Assert (!(Run @('layers',$saved)).layers[0].mask) 'Applied mask remained in the project'
    $null=Run @('new','11','8','80224466',$saved,'select-rect:replace:3,1,6,6','mask-set',
        'mask-properties:53,1','layer-duplicate','mask-apply')
    ColorAt $saved 2 2 '80224466' 1
    ColorAt $saved 2 2 '3C224466' 2
    ColorAt $saved 10 2 '3C224466' 2
    ColorAt $saved 6 2 '80224466' 2
    $state=(Run @('layers',$saved)).layers
    Assert ($state[0].mask -and !$state[1].mask) 'Baking the mask changed a sibling layer'
    $null=Run @('new','11','3','00000000',$saved,
        'shape:rect-fill:pixel:1:FF204060:0,1,11,2','shape:rect-fill:pixel:1:80204060:0,2,11,3',
        'layer-add:Paint','fill:7FAA1122','select-rect:replace:5,0,6,3','mask-set',
        'mask-properties:53,1','layer-opacity:65')
    ColorAt $saved 1 0 '27AA1122'
    ColorAt $saved 1 1 'FF353957'
    ColorAt $saved 1 2 '93453450'
    foreach($column in 6,10) {
        ColorAt $saved $column 0 '53AA1122'
        ColorAt $saved $column 1 'FF4D314C'
        ColorAt $saved $column 2 'A9642942'
    }
    $null=Run @('edit',$maskProps,$saved,'select-alpha:replace:128','fill:FFFFFFFF')
    ColorAt $saved 0 0 'FF224466' 1
    ColorAt $saved 3 3 'FFFFFFFF' 1
    $maskExport=Join-Path $root 'raw-mask.png'
    $null=Run @('new','9','9','FF224466',$maskProps,'select-rect:replace:4,4,1,1','mask-set',
        'mask-feather:1','mask-properties:25,0')
    $maskExportSize=Run @('extract',$maskProps,$maskExport,'mask','select-rect:replace:3,3,3,3')
    Assert ($maskExportSize.width -eq 3 -and $maskExportSize.height -eq 3) 'Mask extract crop did not use selection bounds'
    ColorAt $maskExport 1 1 'FF404040'
    ColorAt $maskExport 0 1 'FF202020'
    ColorAt $maskExport 0 0 'FF101010'
    $null=Run @('extract',$maskProps,$maskExport,'mask')
    ColorAt $maskExport 0 0 'FF000000'
    ColorAt $maskExport 4 4 'FF404040'
    foreach($extension in 'bmp','tiff') {
        $encoded=Join-Path $root "raw-mask.$extension"
        $null=Run @('extract',$maskProps,$encoded,'mask')
        ColorAt $encoded 4 4 'FF404040'
        ColorAt $encoded 0 0 'FF000000'
    }
    $hash=(Get-FileHash $maskExport).Hash
    & $Executable extract $maskExport $maskExport mask 2>$null | Out-Null
    Assert ($LASTEXITCODE -ne 0 -and (Get-FileHash $maskExport).Hash -eq $hash) 'Missing mask changed the output'

    $imported=Join-Path $root 'imported-mask.fw3edit'
    $null=Run @('new','9','9','FF224466',$imported,"mask-import:luma:$maskExport")
    ColorAt $imported 4 4 '40224466'
    ColorAt $imported 3 3 '10224466'
    ColorAt $imported 0 0 '00000000'
    ColorAt $imported 0 0 'FF224466' 1
    $alphaSource=Join-Path $root 'alpha mask.png'
    $null=Run @('new','2','1','00000000',$alphaSource,'stroke:1:FF00FF00:1,0')
    $null=Run @('new','4','2','FF4477AA',$imported,'mask-set','mask-properties:25,0',"mask-import:alpha:$alphaSource")
    ColorAt $imported 0 0 '00000000'
    ColorAt $imported 1 0 '404477AA'
    ColorAt $imported 2 1 'BF4477AA'
    ColorAt $imported 3 1 'FF4477AA'
    $maskState=(Run @('layers',$imported)).layers[0]
    Assert ($maskState.maskEnabled -and $maskState.maskDensity -eq 100) 'Import did not activate the new mask'
    $null=Run @('new','9','1','80FFFFFF',$alphaSource)
    $null=Run @('new','9','1','FF102030',$imported,'layer-add:Tint','fill:80C0A070',"mask-import:alpha:$alphaSource")
    ColorAt $imported 0 0 'FF3C4040'
    ColorAt $imported 8 0 'FF3C4040'
    $null=Run @('new','1','1','80FF0000',$alphaSource)
    $null=Run @('new','1','1','FF4477AA',$imported,"mask-import:luma:$alphaSource")
    ColorAt $imported 0 0 '1B4477AA'
    $hash=(Get-FileHash $imported).Hash
    & $Executable edit $imported $imported 'mask-import:green:any.png' 2>$null | Out-Null
    Assert ($LASTEXITCODE -ne 0 -and (Get-FileHash $imported).Hash -eq $hash) 'Invalid mask import changed the destination'

    $alphaDoc=Join-Path $root 'alpha-source.fw3edit'
    $null = Run @('new','16','12','FF000000',$alphaDoc,'layer-add:Top',
        'shape:rect-fill:pixel:1:FFFF0000:2,2,6,10','shape:rect-fill:pixel:1:8000FF00:6,2,12,10',
        'select-rect:replace:2,2,9,6','mask-set','select-clear','layer-opacity:50','layer-visible:0','layer-lock:1')
    $null = Run @('edit',$alphaDoc,$saved,'select-alpha:replace:65','layer-select:1','fill:FFFFFFFF')
    ColorAt $saved 3 3 'FFFFFFFF'
    ColorAt $saved 7 3 'FF000000'
    ColorAt $saved 3 8 'FF000000'
    $null = Run @('edit',$alphaDoc,$saved,'select-alpha:replace:64','layer-select:1','fill:FFFFFFFF')
    ColorAt $saved 7 3 'FFFFFFFF'
    ColorAt $saved 11 3 'FF000000'
    $null = Run @('edit',$alphaDoc,$saved,'select-rect:replace:0,0,16,12','select-alpha:subtract:65','layer-select:1','fill:FFFFFFFF')
    ColorAt $saved 3 3 'FF000000'
    ColorAt $saved 7 3 'FFFFFFFF'
    $null = Run @('edit',$alphaDoc,$saved,'select-rect:replace:0,0,4,4','select-alpha:intersect:64','layer-select:1','fill:FFFFFFFF')
    ColorAt $saved 3 3 'FFFFFFFF'
    ColorAt $saved 0 0 'FF000000'
    ColorAt $saved 7 3 'FF000000'
    $alphaHash=(Get-FileHash $saved).Hash
    & $Executable edit $alphaDoc $saved 'select-alpha:replace:255' 'layer-select:1' 'fill:FFFFFFFF' 2>$null | Out-Null
    Assert ($LASTEXITCODE -ne 0 -and (Get-FileHash $saved).Hash -eq $alphaHash) 'An empty alpha selection changed output'

    $corrupt = Join-Path $root 'truncated.fw3edit'
    $rows=Join-Path $root 'sample-rows.fw3edit'
    $merged=Join-Path $root 'sample-merged.png'
    $null=Run @('new','513','1100','80204060',$rows,'layer-add:stripe',
        'shape:rect-fill:pixel:1:FFAA7744:145,55,390,1060',
        'select-ellipse:replace:155,7,255,1084','select-save:Saved','mask-from-selection:9','select-clear',
        'layer-mode:soft-light','vector-add:shape:rect-fill:pixel:1:FF4488CC:40,496,265,514')
    $null=Run @('export',$rows,$merged)
    foreach($point in '0,0,25','512,1099,25','148,46,22','391,510,25','251,511,3','80,513,0','264,515,25','220,1022,17') {
        $xy=$point.Split(',')
        $fromFile=Run (@('sample',$rows)+$xy)
        $fromImage=Run (@('sample',$merged)+$xy)
        Assert ($fromFile.argb -eq $fromImage.argb) "Scanline mismatch at $point"
    }
    ColorAt $rows 250 512 'FF4488CC' 3
    ColorAt $rows 250 1030 'FFAA7744' 2
    foreach($bad in '513,0','0,1100','0,0,26','0,0,1,4'){
        $argsList=$bad.Split(',')
        & $Executable sample $rows @argsList 2>$null | Out-Null
        Assert ($LASTEXITCODE -ne 0) "Accepted invalid sample $bad"
    }
    $bytes=[IO.File]::ReadAllBytes($rows)
    [IO.File]::WriteAllBytes($corrupt,$bytes[0..($bytes.Length-2)])
    & $Executable sample $corrupt 0 0 0 1 2>$null | Out-Null
    Assert ($LASTEXITCODE -ne 0) 'Sample skipped truncated data outside its scanlines'
    $binary = [IO.File]::ReadAllBytes($doc)
    [IO.File]::WriteAllBytes($corrupt, $binary[0..($binary.Length - 4)])
    $hash = (Get-FileHash $flat).Hash
    & $Executable edit $corrupt $flat 2>$null
    Assert ($LASTEXITCODE -ne 0 -and (Get-FileHash $flat).Hash -eq $hash) 'Corrupt project changed an existing output'
    'Layer I/O, blend/alpha, locks, masks, reflections, alpha selections, selection copying, export, movement and corrupt-input protection passed.'
} finally {
    foreach ($file in Get-ChildItem -LiteralPath $root -File) { Remove-Item -LiteralPath $file.FullName }
    Remove-Item -LiteralPath $root
}
