param([switch]$Baseline,[ValidateRange(0,500)][int]$Runs=8,[switch]$MeasureApply)
$ErrorActionPreference='Stop'
$root=New-Item -ItemType Directory -Path "$PSScriptRoot/../build/cancel-$([guid]::NewGuid().ToString('N'))"
$ctl=(Resolve-Path "$PSScriptRoot/../../FW3 CLI_Set/build/release/Release/fw3-control.exe").Path
$bin=if($Baseline){'pre-cancel'}else{'Release'}
$gui=(Resolve-Path "$PSScriptRoot/../build/$bin/FW3ImageEdit.exe").Path
$cli=(Resolve-Path "$PSScriptRoot/../build/$bin/fw3imgedit.exe").Path
Add-Type -AssemblyName UIAutomationClient,UIAutomationTypes
Add-Type @'
using System;
using System.Runtime.InteropServices;
public static class CancelTest {
    [DllImport("user32.dll",CharSet=CharSet.Unicode)]public static extern IntPtr FindWindowEx(IntPtr p,IntPtr a,string cls,IntPtr t);
    [DllImport("user32.dll")]public static extern IntPtr GetDlgItem(IntPtr p,int id);
    [DllImport("user32.dll",CharSet=CharSet.Unicode)]public static extern IntPtr SendMessage(IntPtr h,int m,int w,string text);
    [DllImport("user32.dll")]public static extern IntPtr SendMessage(IntPtr h,int m,int w,int l);
    [DllImport("user32.dll")]public static extern bool PostMessage(IntPtr h,int m,int w,int l);
    [DllImport("user32.dll",CharSet=CharSet.Unicode)]static extern int GetWindowText(IntPtr h,System.Text.StringBuilder b,int n);
    public static string Name(IntPtr h) {
        var b=new System.Text.StringBuilder(1024);
        GetWindowText(h,b,b.Capacity);
        return b.ToString();
    }
}
'@
function Get-State { & $ctl attach $proc.Id canvas info |ConvertFrom-Json }
function Command([int]$id) { $null=[CancelTest]::SendMessage($main,273,$id,0) }
function Set-Field([int]$id,[string]$value) {
    $box=[CancelTest]::GetDlgItem($panel,$id)
    if(!$box){throw "Missing field $id"}
    $null=[CancelTest]::SendMessage($box,12,0,$value)
    Command (0x3000000+$id)
}
function Wait-Free {
    $limit=[datetime]::Now.AddSeconds(12)
    do {
        $info=Get-State
        if([datetime]::Now -gt $limit){throw "Editor remained busy $info"}
    }while($info.busy -or !$info.width)
    $info
}
function Save-Snapshot($name){
    $null=& $ctl attach $proc.Id canvas snapshot "$root/$name.png"
    if($LASTEXITCODE){throw 'Snapshot failed'}
    (Get-FileHash "$root/$name.png").Hash
}
$src="$root/8K.fw3edit"
try {
    $null=& $cli new 4320 7680 FF14536D $src gradient:linear:FF213549:FFF5A863:0,0,4319,7679 layer-add:Wash fill:80505152 select-ellipse:replace:240,800,3800,6100 mask-from-selection:48 select-clear
    if($LASTEXITCODE){throw 'Fixture failed'}
    $proc=Start-Process $gui -WindowStyle Hidden -ArgumentList ('"'+$src+'"') -PassThru
    Start-Sleep -Milliseconds 1300
    $main=[IntPtr](& $ctl attach $proc.Id info|ConvertFrom-Json).hwnd
    $view=[CancelTest]::FindWindowEx($main,0,'FW3ImageEdit.Canvas',0)
    $panel=[CancelTest]::FindWindowEx($view,0,'Static',0)
    $original=Wait-Free
    $hash=Save-Snapshot 'before'
    $element=[Windows.Automation.AutomationElement]::FromHandle($view)
    $null=$element.Current.Name
    $times=@()
    $ipc=@()
    for($i=1;$i -le $Runs;++$i){
        if($i%2){
            Command 306
            Set-Field 1001 '3645'
        }else{
            Command 893
            $null=[CancelTest]::SendMessage([CancelTest]::GetDlgItem($panel,1031),241,1,0)
            Set-Field 1138 '23.7'
        }
        if($i%4 -ge 2){Start-Sleep -Milliseconds 55}
        Command 1120
        if(!$Baseline -and [CancelTest]::Name($view) -notmatch 'Esc 취소'){throw "Missing active status $([CancelTest]::Name($view))"}
        if(!$Baseline -and $i -eq 1){
            $uia=$element.Current.Name
            if($uia -notmatch 'Esc 취소'){throw "Missing UIA shortcut $uia"}
        }
        Start-Sleep -Milliseconds 15
        $sw=[Diagnostics.Stopwatch]::StartNew()
        if(![CancelTest]::PostMessage($view,256,27,1)){throw 'Esc failed'}
        if(!$Baseline){
            while([CancelTest]::Name($view) -notmatch '이미지 처리 취소됨'){
                if($sw.ElapsedMilliseconds -gt 3500){throw "Cancellation missing $([CancelTest]::Name($view))"}
                $next=$sw.ElapsedTicks+[long]([Diagnostics.Stopwatch]::Frequency/4000)
                while($sw.ElapsedTicks -lt $next){[Threading.Thread]::SpinWait(100)}
            }
            $times+=$sw.Elapsed.TotalMilliseconds
        }
        $state=Wait-Free
        $ipc+=$sw.Elapsed.TotalMilliseconds
        "Run $i ready with IPC $([math]::Round($sw.Elapsed.TotalMilliseconds,2)) ms, revision $($state.revision), width $($state.width)"
        if($Baseline){
            if(!$state.dirty){throw 'Expected the prior version to commit'}
            Command 205
            if((Wait-Free).dirty){throw 'Baseline undo failed'}
        }elseif($state.dirty -or $state.revision -ne $original.revision -or $state.width -ne 4320 -or $state.height -ne 7680){
            throw "Cancelled document changed $state"
        }
    }
    if($times.Count){
        if($element.Current.Name -notmatch '이미지 처리 취소됨'){throw 'Missing accessible cancellation status'}
        Command 206
        if((Wait-Free).dirty){throw 'Cancelled transform entered redo history'}
        $sorted=$times|Sort-Object
        "Esc to UI status ms median $($sorted[[int][math]::Floor(($Runs-1)/2)]) p95 $($sorted[[int][math]::Ceiling(.95*$Runs)-1]) max $($sorted[-1])"
        $sorted=$ipc|Sort-Object
        "Esc to IPC ready ms median $($sorted[[int][math]::Floor(($Runs-1)/2)]) p95 $($sorted[[int][math]::Ceiling(.95*$Runs)-1]) max $($sorted[-1])"
    }
    if((Save-Snapshot 'after') -ne $hash){throw 'Image changed'}
    if($MeasureApply){
        $samples=@()
        $cpu=@()
        for($i=0;$i -le 7;++$i){
            $proc.Refresh()
            $start=$proc.TotalProcessorTime
            Command 306
            Set-Field 1001 '3645'
            Start-Sleep -Milliseconds 130
            $sw=[Diagnostics.Stopwatch]::StartNew()
            Command 1120
            $done=Wait-Free
            $sw.Stop()
            $proc.Refresh()
            if(!$done.dirty -or $done.width -ne 3645 -or $done.height -ne 6480){throw "Pending preview failed $done"}
            if($i){
                $samples+=$sw.Elapsed.TotalMilliseconds
                $cpu+=($proc.TotalProcessorTime-$start).TotalMilliseconds
            }else{"Applied pixel snapshot $(Save-Snapshot 'applied')"}
            Command 205
            if((Wait-Free).dirty){throw 'Apply undo failed'}
        }
        "Apply baseline=$Baseline median ms $(($samples|Sort-Object)[3]), CPU ms $(($cpu|Sort-Object)[3])"
    }
    Command 306
    Set-Field 1001 '3888'
    Start-Sleep -Milliseconds 70
    Set-Field 1001 '2160'
    Command 1120
    $done=Wait-Free
    if(!$done.dirty -or $done.width -ne 2160 -or $done.height -ne 3840){throw "Apply failed $done"}
    Command 205
    if((Wait-Free).dirty -or (Save-Snapshot 'undo') -ne $hash){throw 'Undo failed'}
    'Snapshots, subsequent apply and undo matched.'
} finally {
    if($main){$null=[CancelTest]::PostMessage($main,16,0,0)}
    if($proc -and !$proc.WaitForExit(3000)){$proc.Kill();$proc.WaitForExit()}
    Remove-Item -LiteralPath $root.FullName -Recurse -Force
}
