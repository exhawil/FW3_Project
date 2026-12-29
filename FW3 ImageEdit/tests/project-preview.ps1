param([string]$Baseline="$PSScriptRoot/../build/pre-project-preview/fw3imgedit.exe",
      [string]$Candidate="$PSScriptRoot/../build/Release/fw3imgedit.exe",
      [switch]$Reverse,[switch]$SkipTiming,[switch]$Native)
$ErrorActionPreference='Stop'
$dir=New-Item -ItemType Directory -Path "$PSScriptRoot/../build/project-preview-$([guid]::NewGuid().ToString('N'))"
$apps=@((Resolve-Path $Baseline).Path,(Resolve-Path $Candidate).Path)
function New-Fixture([string]$name,[int]$w,[int]$h,[string]$base,[string[]]$commands){
    $path="$dir/$name.fw3edit"
    $null=& $apps[0] new $w $h $base $path @commands
    if($LASTEXITCODE){throw "Fixture failed $name"}
    $path
}
function Read-Preview([int]$which,[string]$path,[int]$w,[int]$h,[switch]$Invalid){
    $start=[Diagnostics.ProcessStartInfo]::new($apps[$which])
    foreach($arg in @('preview',$path,$w,$h)){$start.ArgumentList.Add("$arg")}
    $start.UseShellExecute=$false
    $start.CreateNoWindow=$true
    $start.RedirectStandardOutput=$true
    $start.RedirectStandardError=$true
    $out=[IO.MemoryStream]::new()
    $p=[Diagnostics.Process]::Start($start)
    try{
        $errors=$p.StandardError.ReadToEndAsync()
        $drain=$p.StandardOutput.BaseStream.CopyToAsync($out)
        $peak=0L
        while(!$p.WaitForExit(5)){
            $p.Refresh()
            if(!$p.HasExited){$peak=[math]::Max($peak,$p.PeakWorkingSet64)}
        }
        $drain.GetAwaiter().GetResult()|Out-Null
        if($Invalid){
            if(!$p.ExitCode -or $out.Length){throw "Accepted invalid project $path"}
            return
        }
        if($p.ExitCode -or $out.Length -lt 20){throw "Preview failed $path $($errors.Result)"}
        $out.Position=0
        [pscustomobject]@{Hash=[Convert]::ToHexString([Security.Cryptography.SHA256]::HashData($out))
            Ms=($p.ExitTime-$p.StartTime).TotalMilliseconds;Cpu=$p.TotalProcessorTime.TotalMilliseconds;MiB=$peak/1MB}
    }finally{$out.Dispose();$p.Dispose()}
}
function Compare-File([string]$path,[int]$w=2048,[int]$h=2048){
    $a=Read-Preview 0 $path $w $h
    $b=Read-Preview 1 $path $w $h
    if($a.Hash -ne $b.Hash){throw "Pixels differ for $path"}
    foreach($j in 0,1){
        $null=& $apps[$j] export $path "$dir/$j.png" 343x235
        if($LASTEXITCODE){throw "Export failed for $path"}
    }
    if((Get-FileHash "$dir/0.png").Hash -ne (Get-FileHash "$dir/1.png").Hash){throw "Export differs for $path"}
}
try {
    $small=New-Fixture small 25 19 00000000 @('stroke:7:88AAFF11:2,3;22,14')
    $null=& $apps[0] export $small "$dir/small.png"
    if($LASTEXITCODE){throw 'Bitmap fixture failed'}
    $mixed=New-Fixture mixed 811 643 00887733 @(
        'layer-opacity:47','layer-add:Lower','gradient:linear:44AA33EE:F033EE11:0,0,810,642',
        'select-ellipse:replace:77,88,602,484','select-save:Oval','mask-set','mask-properties:64,1','select-clear',
        'layer-add:Narrow','stroke:31:9A122377:13,55;689,511','layer-mode:screen','layer-opacity:74',
        'select-rect:replace:15,16,470,306','mask-set','select-clear',
        'vector-add:shape:rect-fill:aa:2:80FF2200:1,1,111,99','select-rect:replace:5,5,70,70','mask-set','select-clear',
        "paste-file:object:42,17:$dir/small.png",'layer-add:Hidden','fill:FFFFFFFF','layer-visible:0')
    Compare-File $mixed
    Compare-File $mixed 416 180
    $inputDir=New-Item -ItemType Directory -Path "$dir/input"
    Copy-Item -LiteralPath $mixed -Destination $inputDir.FullName
    [IO.File]::WriteAllText("$dir/empty.txt",'')
    foreach($ext in 'bmp','png','jpg','tiff','fw3edit'){
        $dest="mixed.fw3edit.$ext"
        foreach($j in 0,1){
            $null=& $apps[$j] batch $inputDir.FullName "$dir/$j" "$dir/empty.txt" --format $ext
            if($LASTEXITCODE){throw "Batch failed for $ext"}
            if($ext -ne 'fw3edit'){
                $null=& $apps[$j] export $mixed "$dir/$j.$ext"
                if($LASTEXITCODE){throw "Original size export failed for $ext"}
                if((Get-FileHash "$dir/$j.$ext").Hash -ne (Get-FileHash "$dir/$j/$dest").Hash){
                    throw "Batch and export differ for $ext"
                }
            }
        }
        if((Get-FileHash "$dir/0/$dest").Hash -ne (Get-FileHash "$dir/1/$dest").Hash){throw "Batch changed $ext"}
    }
    'Full-size export and batch outputs matched, including layered project round-trip.'
    foreach($mode in 'normal','multiply','screen','overlay','darken','lighten','difference','exclusion','hard-light','additive','color-dodge','color-burn','soft-light','subtract','divide'){
        $file=New-Fixture $mode 521 379 86AA00CC @('layer-add:Upper','gradient:linear:001177AA:FFFF2255:0,0,520,378',
            'select-ellipse:replace:89,18,404,304','mask-set','mask-properties:53,1','select-clear','layer-opacity:75',"layer-mode:$mode")
        Compare-File $file
    }
    Compare-File (New-Fixture hidden 103 157 FFFFFFFF @('layer-visible:0'))
    Compare-File (New-Fixture disabled 371 223 8080FF00 @('select-ellipse:replace:11,22,120,100','mask-set','mask-properties:63,0'))
    Compare-File (New-Fixture shape 310 440 00000000 @('vector-add:shape:rect-fill:aa:1:FA336699:17,18,200,380','layer-add:Wash','fill:70707777'))
    $raw=[IO.File]::ReadAllBytes($mixed)
    foreach($n in 32,[int]($raw.Length/2),($raw.Length-1)){
        [IO.File]::WriteAllBytes("$dir/broken.fw3edit",$raw[0..($n-1)])
        Read-Preview 1 "$dir/broken.fw3edit" 416 180 -Invalid
    }
    [IO.File]::WriteAllBytes("$dir/broken.fw3edit",($raw+[byte]1))
    Read-Preview 1 "$dir/broken.fw3edit" 416 180 -Invalid
    $original=(Get-FileHash "$dir/1.png").Hash
    $null=& $apps[1] export "$dir/broken.fw3edit" "$dir/1.png" 2>$null
    if(!$LASTEXITCODE -or (Get-FileHash "$dir/1.png").Hash -ne $original){throw 'Corrupt export damaged existing file'}
    'All blend modes, partial layers, masks, vectors, bitmap objects, hidden layers and corrupt previews passed.'
    if($SkipTiming){return}
    $big=New-Fixture large 4320 7680 FF14536D @('gradient:linear:FF213549:FFF5A863:0,0,4319,7679',
        'layer-add:Wash','fill:80505152','select-ellipse:replace:240,800,3800,6100','select-save:Oval',
        'mask-from-selection:48','select-clear','vector-add:shape:rect-fill:pixel:1:FF4488CC:2050,3780,2280,3920')
    if($Native){
        & "$PSScriptRoot/../build/tests/Release/imageedit-resample-test.exe" --project $big
        if($LASTEXITCODE){throw 'Native project test failed'}
    }
    $data=@{0=@();1=@()}
    foreach($i in 0..7){
        $first=($i+[int]$Reverse.IsPresent)%2
        $run=@{}
        foreach($j in $first,(1-$first)){
            $run[$j]=Read-Preview $j $big 416 180
            if($i){$data[$j]+=$run[$j]}
        }
        if($run[0].Hash -ne $run[1].Hash){throw 'Large preview mismatch'}
    }
    foreach($j in 0,1){
        $samples=$data[$j]
        "Build $j median ms $(($samples.Ms|Sort-Object)[3]), CPU ms $(($samples.Cpu|Sort-Object)[3]), peak MiB $(($samples.MiB|Sort-Object)[3])"
    }
}finally{Remove-Item -LiteralPath $dir.FullName -Recurse -Force}
