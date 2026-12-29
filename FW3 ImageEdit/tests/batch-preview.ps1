param([string]$Baseline="$PSScriptRoot/../build/preview-before64.exe",
      [string]$Candidate="$PSScriptRoot/../build/tests/Release/imageedit-resample-test.exe",
      [string]$Cli="$PSScriptRoot/../build/Release/fw3imgedit.exe")
$ErrorActionPreference='Stop'
$apps=@((Resolve-Path $Baseline).Path,(Resolve-Path $Candidate).Path)
$Cli=(Resolve-Path $Cli).Path
$dir=New-Item -ItemType Directory -Path "$PSScriptRoot/../build/batch-preview-$([guid]::NewGuid())"
$folder=New-Item -ItemType Directory "$dir/input"
$target=New-Item -ItemType Directory "$dir/output"
function New-Source([int]$w,[int]$h,[string]$name,[string[]]$ops){
    $null=& $Cli new $w $h FF345678 "$folder/$name" @ops
    if($LASTEXITCODE){throw "Fixture failed $name"}
}
function Measure-Preview([int]$id){
    $start=[Diagnostics.ProcessStartInfo]::new($apps[$id])
    foreach($arg in @('--batch-preview',$folder.FullName,"$dir/$id.raw")){$start.ArgumentList.Add($arg)}
    $start.UseShellExecute=$false
    $start.CreateNoWindow=$true
    $start.RedirectStandardOutput=$true
    $p=[Diagnostics.Process]::Start($start)
    try{
        $peak=0L
        while(!$p.WaitForExit(3)){
            $p.Refresh()
            if(!$p.HasExited){$peak=[math]::Max($peak,$p.PeakWorkingSet64)}
        }
        $result=$p.StandardOutput.ReadToEnd().Trim()
        if($p.ExitCode -or $result -notmatch '^([0-9.]+) 3 1$'){throw "Preview failed $result"}
        [pscustomobject]@{ID=$id;Hash=(Get-FileHash "$dir/$id.raw").Hash;Ms=[double]$Matches[1]
            Cpu=$p.TotalProcessorTime.TotalMilliseconds;MiB=$peak/1MB}
    }finally{$p.Dispose()}
}
try{
    New-Source 4320 7680 'a.png' @('gradient:linear:00345678:FFAC2356:0,0,4319,7679')
    [IO.File]::WriteAllText("$dir/recipe.txt",'')
    $start=[Diagnostics.ProcessStartInfo]::new($Cli)
    foreach($arg in @('batch',$folder.FullName,$target.FullName,"$dir/recipe.txt")){$start.ArgumentList.Add($arg)}
    $start.UseShellExecute=$false
    $start.CreateNoWindow=$true
    $start.RedirectStandardOutput=$true
    $start.RedirectStandardError=$true
    $p=[Diagnostics.Process]::Start($start)
    try{
        $deadline=[datetime]::UtcNow.AddSeconds(30)
        while(![IO.Directory]::GetFiles($target.FullName,'.fw3-save-*.tmp').Length){
            if($p.HasExited -or [datetime]::UtcNow -gt $deadline){throw 'Temporary output not observed'}
            [Threading.Thread]::Sleep(2)
        }
        $guard=[IO.File]::Open("$target/a.png.png",'CreateNew','Write','ReadWrite,Delete')
        try{$guard.WriteByte(123)}finally{$guard.Dispose()}
        if(!$p.WaitForExit(30000)){throw 'Timeout'}
        $result=$p.StandardOutput.ReadToEnd()|ConvertFrom-Json
        $err=$p.StandardError.ReadToEnd()
        if($p.ExitCode -ne 1 -or $result.failed -ne 1 -or $result.completed -ne 0 -or
            $err -notmatch '"a\.png": Output already exists' -or [IO.File]::ReadAllBytes("$target/a.png.png")[0] -ne 123 -or
            (Get-Item "$target/a.png.png").Length -ne 1 -or @(Get-ChildItem $target -Force).Count -ne 1){
            throw "Concurrent output was not protected $err"
        }
        "Concurrent destination preserved. $err"
    }finally{if(!$p.HasExited){$p.Kill();$p.WaitForExit()};$p.Dispose()}
    New-Source 4097 2301 'b.jpg' @('gradient:linear:FF274A77:FFFFDE64:0,0,4096,2300')
    New-Source 103 77 'c.fw3edit' @('layer-add:top','fill:804488FF')
    New-Source 120 100 'd.bmp' @()
    [IO.File]::WriteAllBytes("$folder/0.png",[byte[]]@(1,2,3))
    $runs=foreach($i in 0..7){
        $pair=foreach($id in ($i%2),(1-$i%2)){Measure-Preview $id}
        if($pair[0].Hash -ne $pair[1].Hash){throw 'Preview bytes or order changed'}
        if($i){$pair}
    }
    foreach($id in 0,1){
        $group=@($runs|Where-Object ID -eq $id)
        [pscustomobject]@{ID=$id;MedianMs=($group.Ms|Sort-Object)[3];CpuMs=($group.Cpu|Sort-Object)[3]
            PeakMiB=[math]::Round(($group.MiB|Measure-Object -Maximum).Maximum,1)}
    }
}finally{
    if($dir.Parent.FullName -eq (Resolve-Path "$PSScriptRoot/../build").Path -and $dir.Name.StartsWith('batch-preview-')){
        Remove-Item -LiteralPath $dir.FullName -Recurse -Force
    }
}
