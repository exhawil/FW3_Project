param([ValidateRange(1,20)][int]$Runs=3,[switch]$Measure,[switch]$Reverse,
      [string]$Baseline='pre-png51',[switch]$ComparePngPixels,
      [string]$Bin="$PSScriptRoot/../build/Release")
$ErrorActionPreference='Stop'
$dir=New-Item -ItemType Directory -Path "$PSScriptRoot/../build/save-ui-$([guid]::NewGuid().ToString('N'))"
$ctl=(Resolve-Path "$PSScriptRoot/../../FW3 CLI_Set/build/release/Release/fw3-control.exe").Path
$bin=(Resolve-Path $Bin).Path
$cli="$bin/fw3imgedit.exe"
Add-Type -AssemblyName UIAutomationClient,UIAutomationTypes
Add-Type @'
using System;
using System.Runtime.InteropServices;
public static class SaveProbe {
    [DllImport("user32.dll",CharSet=CharSet.Unicode)]public static extern IntPtr FindWindowEx(IntPtr p,IntPtr a,string cls,IntPtr t);
    [DllImport("user32.dll")]public static extern IntPtr GetLastActivePopup(IntPtr h);
    [DllImport("user32.dll")]public static extern IntPtr GetDlgItem(IntPtr h,int id);
    [DllImport("user32.dll")]public static extern bool PostMessage(IntPtr h,int m,int w,int l);
    [DllImport("user32.dll",CharSet=CharSet.Unicode)]static extern int GetWindowText(IntPtr h,System.Text.StringBuilder b,int n);
    public static string Name(IntPtr h) {
        var b=new System.Text.StringBuilder(1024);
        GetWindowText(h,b,b.Capacity);
        return b.ToString();
    }
}
'@
function Get-State {
    $info=& $ctl attach $proc.Id canvas info|ConvertFrom-Json
    if($LASTEXITCODE -or !$info){throw 'Canvas unavailable'}
    return $info
}
function Get-SnapshotHash($name) {
    $null=& $ctl attach $proc.Id canvas snapshot "$dir/$name.png"
    if($LASTEXITCODE){throw 'Snapshot failed'}
    return (Get-FileHash "$dir/$name.png").Hash
}
function Wait-Ready {
    $timer=[Diagnostics.Stopwatch]::StartNew()
    do {
        $state=Get-State
        if($timer.ElapsedMilliseconds -gt 20000){throw 'Editor not ready'}
    }while($state.busy -or !$state.width)
    return $state
}
function Request-Save([bool]$closing){
    if(!$closing){$null=[SaveProbe]::PostMessage($main,273,201,0);return}
    $null=[SaveProbe]::PostMessage($main,16,0,0)
    $timer=[Diagnostics.Stopwatch]::StartNew()
    do{
        Start-Sleep -Milliseconds 5
        $dlg=[SaveProbe]::GetLastActivePopup($main)
        if($timer.ElapsedMilliseconds -gt 5000){throw 'No close confirmation'}
    }until($dlg -ne $main -and [SaveProbe]::GetDlgItem($dlg,6) -ne [IntPtr]::Zero)
    $null=[SaveProbe]::PostMessage($dlg,273,6,0)
}
function Compare-Save($file,$ext){
    $apps=@()
    try{
        foreach($build in $Baseline,'Release'){
            $copy="$dir/$build.$ext"
            Copy-Item -LiteralPath $file -Destination $copy
            $exe=if($build -eq 'Release'){"$bin/FW3ImageEdit.exe"}else{"$PSScriptRoot/../build/$build/FW3ImageEdit.exe"}
            $proc=Start-Process $exe -WindowStyle Hidden -ArgumentList ('"'+$copy+'"') -PassThru
            $app=[pscustomobject]@{Process=$proc;Window=[IntPtr]::Zero;File=$copy;Times=@();Cpu=@()}
            $apps+=$app
            Start-Sleep -Milliseconds 1200
            $app.Window=[IntPtr](& $ctl attach $proc.Id info|ConvertFrom-Json).hwnd
            $null=Wait-Ready
        }
        foreach($i in 0..$Runs){
            $first=($i+[int]$Reverse.IsPresent)%2
            $y=3700+32*$i
            foreach($j in $first,(1-$first)){
                $app=$apps[$j]
                $proc=$app.Process
                $main=$app.Window
                $null=& $ctl attach $proc.Id brush "stroke:21,100,100,smooth:167B72:2000,$y;2270,$y"
                if(!(Wait-Ready).dirty -or ![SaveProbe]::Name($main).Contains('*')){throw 'Missing edit'}
                $cpu=$proc.TotalProcessorTime
                $clock=[Diagnostics.Stopwatch]::StartNew()
                Request-Save $false
                while([SaveProbe]::Name($main).Contains('*')){
                    if($clock.ElapsedMilliseconds -gt 20000){throw 'Save timeout'}
                    [Threading.Thread]::Sleep(1)
                }
                if($i){
                    $app.Times+=$clock.Elapsed.TotalMilliseconds
                    $app.Cpu+=($proc.TotalProcessorTime-$cpu).TotalMilliseconds
                }
                if((Wait-Ready).dirty){throw 'Save did not clear dirty flag'}
            }
            if($ext -eq 'png' -and $ComparePngPixels){
                & "$PSScriptRoot/../build/tests/Release/imageedit-png-test.exe" --compare $apps[0].File $apps[1].File
                if($LASTEXITCODE){throw 'PNG pixel mismatch'}
            }elseif((Get-FileHash $apps[0].File).Hash -ne (Get-FileHash $apps[1].File).Hash){throw "Output changed for $ext"}
        }
        foreach($app in $apps){
            $mid=[int][math]::Floor($Runs/2)
            "$([IO.Path]::GetFileName($app.File)) save median $(@($app.Times|Sort-Object)[$mid]) ms CPU $(@($app.Cpu|Sort-Object)[$mid]) ms $((Get-Item $app.File).Length) bytes"
        }
    }finally{
        foreach($app in $apps){
            if($app.Window -ne [IntPtr]::Zero){$null=[SaveProbe]::PostMessage($app.Window,16,0,0)}
            if(!$app.Process.WaitForExit(3000)){$app.Process.Kill();$app.Process.WaitForExit()}
            $app.Process.Dispose()
        }
    }
}
try{
    foreach($ext in 'fw3edit','png'){
        $file="$dir/input.$ext"
        $null=& $cli new 4320 7680 FF14536D $file gradient:linear:FF213549:FFF5A863:0,0,4319,7679
        if($LASTEXITCODE){throw 'Fixture failed'}
        if($Measure){Compare-Save $file $ext;continue}
        $original=(Get-FileHash $file).Hash
        $main=[IntPtr]::Zero
        $proc=Start-Process "$bin/FW3ImageEdit.exe" -WindowStyle Hidden -ArgumentList ('"'+$file+'"') -PassThru
        try {
            Start-Sleep -Milliseconds 1200
            $main=[IntPtr](& $ctl attach $proc.Id info|ConvertFrom-Json).hwnd
            $null=Wait-Ready
            $view=[SaveProbe]::FindWindowEx($main,0,'FW3ImageEdit.Canvas',0)
            $null=& $ctl attach $proc.Id brush 'stroke:21,100,100,smooth:167B72:2000,3700;2270,3700'
            $before=Wait-Ready
            if(!$before.dirty){throw 'Missing edit'}
            $hash=Get-SnapshotHash "$ext-before"
            $element=[Windows.Automation.AutomationElement]::FromHandle($view)
            $null=$element.Current.Name
            $times=@()
            for($i=0;$i -lt $Runs;++$i){
                Request-Save ($i -eq $Runs-1)
                $clock=[Diagnostics.Stopwatch]::StartNew()
                while([SaveProbe]::Name($view) -notmatch 'Esc 취소' -or ![IO.Directory]::GetFiles($dir.FullName,'.fw3-save-*.tmp').Length){
                    if($clock.ElapsedMilliseconds -gt 8000){throw "No writer $([SaveProbe]::Name($view))"}
                    Start-Sleep -Milliseconds 2
                }
                if($i -eq 0 -and $element.Current.Name -notmatch 'Esc 취소'){throw "No UIA shortcut $($element.Current.Name)"}
                Start-Sleep -Milliseconds 15
                $clock.Restart()
                if(![SaveProbe]::PostMessage($view,256,27,1)){throw 'Esc failed'}
                while([SaveProbe]::Name($view) -notmatch '저장 취소됨'){
                    if($clock.ElapsedMilliseconds -gt 5000){throw "Save failed to cancel $([SaveProbe]::Name($view))"}
                    $next=$clock.ElapsedTicks+[long]([Diagnostics.Stopwatch]::Frequency/4000)
                    while($clock.ElapsedTicks -lt $next){[Threading.Thread]::SpinWait(100)}
                }
                $times+=$clock.Elapsed.TotalMilliseconds
                $after=Get-State
                if($element.Current.Name -notmatch '저장 취소됨' -or ($before|ConvertTo-Json) -ne ($after|ConvertTo-Json)){
                    throw "Changed state $after"
                }
                if((Get-FileHash $file).Hash -ne $original -or [IO.Directory]::GetFiles($dir.FullName,'.fw3-save-*.tmp').Length){
                    throw 'Original replaced or temp file left behind'
                }
            }
            if((Get-SnapshotHash "$ext-after") -ne $hash){throw 'Canvas changed'}
            "$ext cancelled including close prompt, ms $times"
            $sorted=$times|Sort-Object
            "$ext median $(@($sorted)[[int][math]::Floor($Runs/2)]) ms, max $(@($sorted)[-1]) ms"
            Request-Save $false
            $saved=Wait-Ready
            if($saved.dirty -or (Get-FileHash $file).Hash -eq $original){throw 'Retry did not save'}
            if($element.Current.Name -notmatch '저장했습니다'){throw "Missing save confirmation $($element.Current.Name)"}
            $pixel=& $cli sample $file 2100 3700 |ConvertFrom-Json
            if($pixel.argb -ne 'FF167B72'){throw "Retry did not preserve edit $pixel"}
            "$ext retry matched edited pixel and cleared dirty flag"
        }finally{
            if($main -ne [IntPtr]::Zero){$null=[SaveProbe]::PostMessage($main,16,0,0)}
            if(!$proc.WaitForExit(3000)){$proc.Kill();$proc.WaitForExit()}
            $proc.Dispose()
        }
    }
}finally{Remove-Item -LiteralPath $dir.FullName -Recurse -Force}
