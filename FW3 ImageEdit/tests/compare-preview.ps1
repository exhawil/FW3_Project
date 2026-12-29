param([string]$Baseline="$PSScriptRoot/../build/pre-photo/fw3imgedit.exe",
      [string]$Candidate="$PSScriptRoot/../build/Release/fw3imgedit.exe",
      [string]$Photo="$env:windir/Web/Wallpaper/ThemeC/img29.jpg")
$ErrorActionPreference='Stop'
$dir=New-Item -ItemType Directory -Path "$PSScriptRoot/../build/preview-$([guid]::NewGuid().ToString('N'))"
$apps=@((Resolve-Path $Baseline).Path,(Resolve-Path $Candidate).Path)
try {
    $alpha="$dir/alpha.png"
    $null=& $Baseline new 2977 2053 00000000 $alpha gradient:linear:00123456:FF4F9E80:0,0,2976,2052
    if($LASTEXITCODE){throw 'PNG fixture failed'}
    foreach($source in $Photo,$alpha){
        foreach($size in '320x200','1001x753','960x600','1280x800','33x2','1x1'){
            foreach($mode in 'preview','export'){
                $files=foreach($i in 0,1){
                    $dest="$dir/$i.png"
                    if($mode -eq 'preview'){
                        $dest="$dir/$i.fwp"
                        $line="preview ""$source"" "+$size.Replace('x',' ')
                        $start=[Diagnostics.ProcessStartInfo]::new($apps[$i],$line)
                        $start.UseShellExecute=$false
                        $start.CreateNoWindow=$true
                        $start.RedirectStandardOutput=$true
                        $p=[Diagnostics.Process]::Start($start)
                        $stream=[IO.File]::Create($dest)
                        try{
                            $p.StandardOutput.BaseStream.CopyTo($stream)
                            $p.WaitForExit()
                            if($p.ExitCode){throw 'Preview failed'}
                        }finally{$stream.Dispose();$p.Dispose()}
                    }else{
                        $null=& $apps[$i] export $source $dest $size
                        if($LASTEXITCODE){throw 'Export failed'}
                    }
                    if(!(Get-Item $dest).Length){throw 'Empty result'}
                    (Get-FileHash $dest).Hash
                }
                if($files[0] -ne $files[1]){throw "Mismatch in $mode $source $size"}
            }
            "$([IO.Path]::GetFileName($source)) $size preview and export matched."
        }
    }
    $bytes=[IO.File]::ReadAllBytes($alpha)
    $broken="$dir/incomplete.png"
    $existing="$dir/existing.png"
    Copy-Item -LiteralPath $alpha -Destination $existing
    $before=(Get-FileHash $existing).Hash
    $half=$bytes[0..[int]($bytes.Length/2)]
    $badEnd=$bytes.Clone()
    $badEnd[-1]=$badEnd[-1] -bxor 1
    foreach($sample in @($half,($half+$bytes[-12..-1]),$bytes[0..($bytes.Length-13)],$badEnd)){
        [IO.File]::WriteAllBytes($broken,$sample)
        & $Candidate export $broken $existing 640x427 2>$null |Out-Null
        if(!$LASTEXITCODE -or (Get-FileHash $existing).Hash -ne $before){throw 'Incomplete source overwrote destination'}
        $hash=(Get-FileHash $broken).Hash
        & $Candidate edit $broken $broken invert 2>$null |Out-Null
        if(!$LASTEXITCODE -or (Get-FileHash $broken).Hash -ne $hash){throw 'Incomplete input overwritten in place'}
    }
    'Four broken PNGs rejected, in-place input and existing output intact.'
} finally {
    Remove-Item -LiteralPath $dir.FullName -Recurse -Force
}
