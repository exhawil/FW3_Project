param([string]$Bin="$PSScriptRoot/../build/Release",[switch]$Baseline,[switch]$Background,[switch]$CloseDuringSave,[switch]$Continuous,[switch]$CleanSwitch)
if($CloseDuringSave -or $CleanSwitch){$Background=$true}
Set-Location "$PSScriptRoot/.."
$ErrorActionPreference='Stop'
$ctl=(Resolve-Path '../FW3 CLI_Set/build/release/Release/fw3-control.exe').Path
$cli=(Resolve-Path "$Bin/fw3imgedit.exe").Path
$dir=New-Item -ItemType Directory -Path ("build/recovery-test-"+[guid]::NewGuid().ToString('N'))
Add-Type @'
using System;
using System.Runtime.InteropServices;
public static class EditOptionsTest {
[DllImport("user32.dll")]public static extern IntPtr GetLastActivePopup(IntPtr h);
[DllImport("user32.dll",CharSet=CharSet.Unicode)]public static extern IntPtr FindWindowEx(IntPtr p,IntPtr a,string cls,IntPtr t);
[DllImport("user32.dll")]public static extern IntPtr SendMessage(IntPtr h,int m,int w,int l);
[DllImport("user32.dll")]public static extern bool PostMessage(IntPtr h,int m,int w,int l);
[StructLayout(LayoutKind.Sequential)]public struct R {public int x,y,w,h;}
[DllImport("user32.dll")]public static extern bool GetClientRect(IntPtr h,out R r);
}
'@


$src=Join-Path $dir.FullName 'input.fw3edit'
$null=& $cli new 4320 7680 FF14536D $src gradient:linear:FF213549:FFF5A863:0,0,4319,7679 layer-add:Wash fill:80505152 select-ellipse:replace:240,800,3800,6100 select-save:Oval mask-from-selection:48 select-clear
if($LASTEXITCODE){throw 'Fixture failed'}
$folder=Join-Path ([Environment]::GetFolderPath('MyDocuments')) 'FW3 Data/FW3 ImageEdit/복구'
$proc=Start-Process "$Bin/FW3ImageEdit.exe" -WindowStyle Hidden -ArgumentList ('"'+$src+'"') -PassThru
function Get-CanvasInfo { & $ctl attach $proc.Id canvas info|ConvertFrom-Json }
function Get-PixelHash($path) {
    $image=[Drawing.Bitmap]::new($path)
    try {
        if($image.Width -ne 4320 -or $image.Height -ne 7680){throw 'Wrong canvas size'}
        $area=[Drawing.Rectangle]::new(0,0,$image.Width,$image.Height)
        $bits=$image.LockBits($area,[Drawing.Imaging.ImageLockMode]::ReadOnly,[Drawing.Imaging.PixelFormat]::Format32bppArgb)
        try {
            $data=[byte[]]::new($bits.Stride*$image.Height)
            [Runtime.InteropServices.Marshal]::Copy($bits.Scan0,$data,0,$data.Length)
            [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData($data))
        } finally {$image.UnlockBits($bits)}
    } finally {$image.Dispose()}
}
function Get-Backups { Get-ChildItem -LiteralPath $folder -Filter "$($proc.Id)-input.fw3edit *.fw3edit" -ErrorAction SilentlyContinue }
function Wait-Writer {
    # Trigger input on real creation of the atomic-save temp file. Do not
    # synthesize WM_TIMER, which would hide scheduling regressions.
    $null=[IO.Directory]::CreateDirectory($folder)
    $watcher=[IO.FileSystemWatcher]::new($folder,'.fw3-save-*.tmp')
    try {
        $change=$watcher.WaitForChanged([IO.WatcherChangeTypes]::Created,12000)
        if($change.TimedOut){throw 'Recovery writer did not start'}
    } finally {$watcher.Dispose()}
}
function Wait-Backup($previous) {
    $limit=[datetime]::Now.AddSeconds(21)
    do {
        Start-Sleep -Milliseconds 80
        $file=Get-Backups | Where-Object FullName -ne $previous | Select-Object -First 1
        if([datetime]::Now -gt $limit){throw 'Missing recovery'}
    } until($file)
    $file.FullName
}
try {
    Start-Sleep -Seconds 2
    $hwnd=[IntPtr](& $ctl attach $proc.Id info|ConvertFrom-Json).hwnd
    $view=[EditOptionsTest]::FindWindowEx($hwnd,0,'FW3ImageEdit.Canvas',0)
    $null=[EditOptionsTest]::SendMessage($hwnd,273,207,0)
    $rect=New-Object EditOptionsTest+R
    if(![EditOptionsTest]::GetClientRect($view,[ref]$rect)){throw 'Missing canvas'}
    $point=[int]($rect.w/2)+65536*[int]($rect.h/2)
    $null=& $ctl attach $proc.Id brush 'stroke:21,100,100,smooth:167B72:2000,3700;2270,3700'
    if(!(Get-CanvasInfo).dirty){throw 'First stroke failed'}
    if($Continuous) {
        $clock=[Diagnostics.Stopwatch]::StartNew()
        foreach($sec in 5,10,15,20,25){
            Start-Sleep -Milliseconds ([Math]::Max(0,1000*$sec-$clock.ElapsedMilliseconds))
            $y=2500+65*$sec
            $null=& $ctl attach $proc.Id brush "stroke:19,90,65,smooth:7B3311:1400,$y;2550,$y"
            if($LASTEXITCODE){throw 'Repeated brush failed'}
        }
        $null=& $ctl attach $proc.Id canvas snapshot "$dir/before.png"
        if((Get-CanvasInfo).revision -ne 6 -or @(Get-Backups).Count){throw 'Unexpected initial state'}
        if($Baseline){Start-Sleep -Milliseconds ([Math]::Max(0,30100-$clock.ElapsedMilliseconds))}
        else {Wait-Writer}
        # Draw across the active layer before the worker has read its pixels.
        foreach($offset in 0,4,8) {
            $p=$point+65536*$offset
            $null=[EditOptionsTest]::SendMessage($view,513,1,($p-30))
            $null=[EditOptionsTest]::SendMessage($view,512,1,($p+30))
            $null=[EditOptionsTest]::SendMessage($view,514,0,($p+30))
        }
        $after=Get-CanvasInfo
        if($after.revision -ne 9){throw "Missing brush input $after"}
        while($clock.ElapsedMilliseconds -lt 34000 -and !@(Get-Backups).Count){Start-Sleep -Milliseconds 30}
        "Continuous baseline=$Baseline ms=$($clock.ElapsedMilliseconds) revision=$($after.revision) backups=$(@(Get-Backups).Count)"
        if($Baseline){return}
        $first=@(Get-Backups)[0].FullName
        if(!$first){throw 'No checkpoint during continuous drawing'}
        $null=& $ctl attach $proc.Id canvas snapshot "$dir/after.png"
        $null=& $cli edit $first "$dir/first.png"
        $initial=Get-PixelHash "$dir/before.png"
        $latest=Get-PixelHash "$dir/after.png"
        if($initial -eq $latest -or $initial -ne (Get-PixelHash "$dir/first.png")){throw 'Checkpoint pixels mixed revisions'}
        $second=Wait-Backup $first
        $null=& $cli edit $second "$dir/second.png"
        if($latest -ne (Get-PixelHash "$dir/second.png")){throw 'Latest strokes missing after idle'}
        'Checkpoint and next idle recovery match revisions 6 and 9.'
        return
    }
    $first=Wait-Backup ''
    $hash=(Get-FileHash $first).Hash
    if($CleanSwitch){
        $null=& $ctl attach $proc.Id undo
        if((Get-CanvasInfo).dirty){throw 'Undo failed to restore clean state'}
    }else{
        $null=& $ctl attach $proc.Id brush 'stroke:21,100,100,smooth:AA2211:2000,3900;2270,3900'
    }
    $idle=[Diagnostics.Stopwatch]::StartNew()
    if($Background){
        $null=[EditOptionsTest]::PostMessage($hwnd,273,204,0)
        do {
            Start-Sleep -Milliseconds 50
            $dlg=[EditOptionsTest]::GetLastActivePopup($hwnd)
            if($idle.ElapsedMilliseconds -gt 3500){throw 'Missing new document dialog'}
        }until($dlg -and $dlg -ne $hwnd)
        $null=[EditOptionsTest]::PostMessage($dlg,273,1,0)
        Start-Sleep -Milliseconds 500
        $null=[EditOptionsTest]::SendMessage($hwnd,273,207,0)
        if(![EditOptionsTest]::GetClientRect($view,[ref]$rect)){throw 'Missing second canvas'}
        $point=[int]($rect.w/2)+65536*[int]($rect.h/2)
    }
    $before=Get-CanvasInfo
    if($Background -and $before.tab -ne 2){throw 'Missing second tab'}
    if($CleanSwitch){
        if(!(Test-Path -LiteralPath $first)){throw 'Backup already gone before checking inactive tab'}
        Start-Sleep -Milliseconds 1500
        if(@(Get-Backups).Count){throw 'Stale backup on inactive clean tab'}
        'Inactive clean tab cleared its recovery after undo.'
        return
    }
    Start-Sleep -Milliseconds ([math]::Max(0,9500-$idle.ElapsedMilliseconds))
    Wait-Writer
    "Recovery write started after $($idle.ElapsedMilliseconds) ms"
    if($CloseDuringSave){
        # Closing the clean tab reactivates the document currently being read.
        $null=[EditOptionsTest]::SendMessage($hwnd,273,1381,0)
        if(![EditOptionsTest]::GetClientRect($view,[ref]$rect)){throw 'Missing restored canvas'}
        $point=[int]($rect.w/2)+65536*[int]($rect.h/2)
    }
    $timer=[Diagnostics.Stopwatch]::StartNew()
    $null=[EditOptionsTest]::SendMessage($view,513,1,$point)
    $null=[EditOptionsTest]::SendMessage($view,512,1,($point+25))
    $null=[EditOptionsTest]::SendMessage($view,514,0,($point+25))
    $timer.Stop()
    Start-Sleep -Milliseconds 850
    $after=Get-CanvasInfo
    "Baseline=$Baseline input ms=$($timer.Elapsed.TotalMilliseconds) revision=$($before.revision)->$($after.revision) backups=$(@(Get-Backups).Count)"
    if((Get-FileHash $first).Hash -ne $hash){throw 'Prior backup changed'}
    if(!$Baseline){
        if($after.revision -eq $before.revision){throw 'Input lost'}
        if($CloseDuringSave){
            if($after.tabs -ne 1 -or $after.tab -ne 1 -or $after.revision -ne 3){throw 'Tab close lost input'}
            if(@(Get-Backups).Count -ne 1){throw 'Closed tab published an obsolete backup'}
        } elseif($Background){
            if(@(Get-Backups).Count -ne 2){throw 'Inactive save interrupted by active stroke'}
            $null=[EditOptionsTest]::SendMessage($hwnd,273,1382,0)
            $current=Get-CanvasInfo
            if($current.tab -ne 1 -or $current.revision -ne 2){throw 'Wrong document or revision'}
        } elseif(@(Get-Backups).Count -ne 1){throw 'Unexpected stale backup'}
        $next=Wait-Backup $first
        $null=& $ctl attach $proc.Id canvas snapshot "$dir/live.png"
        $null=& $cli edit $next "$dir/restored.png"
        if((Get-PixelHash "$dir/live.png") -ne (Get-PixelHash "$dir/restored.png")){throw 'Restored output mismatch'}
        'Recovery PNG matches live canvas'
    }
} finally {
    foreach($i in 1..16){
        $state=Get-CanvasInfo
        if(!$state.busy -and !$state.dirty -and $state.tabs -gt 1){
            $null=[EditOptionsTest]::SendMessage($hwnd,273,1381,0)
            continue
        }
        if(!$state.dirty){break}
        if(!$state.busy){$null=& $ctl attach $proc.Id undo}
        Start-Sleep -Milliseconds 150
    }
    if(!$state.dirty){$null=[EditOptionsTest]::PostMessage($hwnd,16,0,0)}
    if(!$proc.WaitForExit(3500)){throw "QA PID $($proc.Id) did not exit"}
    if(@(Get-Backups).Count){throw 'Recovery left behind'}
    Remove-Item -LiteralPath $dir.FullName -Recurse -Force
}
