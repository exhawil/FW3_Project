param([string]$Baseline="$PSScriptRoot/../build/pre-tiles/FW3ImageEdit.exe",
      [string]$Candidate="$PSScriptRoot/../build/Release/FW3ImageEdit.exe")
$ErrorActionPreference='Stop'
$ctl=(Resolve-Path "$PSScriptRoot/../../FW3 CLI_Set/build/release/Release/fw3-control.exe").Path
$cli=(Resolve-Path "$PSScriptRoot/../build/Release/fw3imgedit.exe").Path
Add-Type @'
using System;
using System.Runtime.InteropServices;
public static class HistoryTest {
[DllImport("user32.dll")]public static extern IntPtr GetLastActivePopup(IntPtr h);
[DllImport("user32.dll")]public static extern IntPtr SendMessage(IntPtr h,int m,int w,int l);
[DllImport("user32.dll")]public static extern bool PostMessage(IntPtr h,int m,int w,int l);
[DllImport("user32.dll")]public static extern IntPtr GetDlgItem(IntPtr h,int id);
}
'@
function Get-State { & $ctl attach $proc.Id canvas info|ConvertFrom-Json }
function Get-CanvasHash($name) {
    $null=& $ctl attach $proc.Id canvas snapshot "$dir/$name.png"
    if($LASTEXITCODE){throw "Snapshot failed $name"}
    (Get-FileHash "$dir/$name.png").Hash
}
$dir=New-Item -ItemType Directory -Path "$PSScriptRoot/../build/undo-$([guid]::NewGuid().ToString('N'))"
try {
    $null=& $cli new 4320 7680 FF334455 "$dir/source.fw3edit"
    if($LASTEXITCODE){throw 'Fixture failed'}
    foreach($build in 'Baseline','Candidate'){
        $exe=if($build -eq 'Baseline'){$Baseline}else{$Candidate}
        $proc=Start-Process $exe -WindowStyle Hidden -ArgumentList ('"'+$dir+'\source.fw3edit"') -PassThru
        $hwnd=0
        try {
            Start-Sleep -Milliseconds 2000
            $hwnd=[IntPtr](& $ctl attach $proc.Id info|ConvertFrom-Json).hwnd
            if((Get-State).width -ne 4320){throw 'Missing canvas'}
            $empty=Get-CanvasHash "$build-empty"
            $proc.Refresh()
            $initial=$proc.PrivateMemorySize64
            $timer=[Diagnostics.Stopwatch]::StartNew()
            foreach($i in 0..99) {
                $start=($i*37)%313
                $end=4319-(($i*53)%281)
                $width=@(1,3,6,8,9,17,24,25)[$i%8]
                $tip=@('smooth','ink','flat')[$i%3]
                $color=if($i%2){'D9BB2266'}else{'AFE3CC33'}
                $op="stroke:$width,80,70,$($tip):$($color):$start,0;$end,7679"
                $null=& $ctl attach $proc.Id brush $op
                if($LASTEXITCODE){throw "Stroke $i failed"}
            }
            $timer.Stop()
            $proc.Refresh()
            $delta=$proc.PrivateMemorySize64-$initial
            if((Get-State).revision -ne 100){throw 'Lost stroke'}
            $painted=Get-CanvasHash "$build-painted"
            if($build -eq 'Baseline'){$expected=$painted}
            if($painted -ne $expected -or $painted -eq $empty){throw 'Brush result changed'}
            $undo=[Diagnostics.Stopwatch]::StartNew()
            foreach($i in 1..100){$null=[HistoryTest]::SendMessage($hwnd,273,205,0)}
            $undo.Stop()
            $left=(Get-State).revision
            if(!$left -and (Get-CanvasHash "$build-undone") -ne $empty){throw 'Undo pixels differ'}
            foreach($i in 1..100){$null=[HistoryTest]::SendMessage($hwnd,273,206,0)}
            if((Get-State).revision -ne 100 -or (Get-CanvasHash "$build-redone") -ne $painted){throw 'Redo mismatch'}
            [pscustomobject]@{Build=$build;UndoCount=100-$left;PrivateGrowthMiB=[math]::Round($delta/1MB,1)
                DrawWithIpcMs=$timer.ElapsedMilliseconds;UndoMs=$undo.ElapsedMilliseconds;Hash=$painted}
            if($build -eq 'Candidate' -and $left){throw 'History truncated'}
        } finally {
            if($hwnd){
                $null=[HistoryTest]::PostMessage($hwnd,16,0,0)
                foreach($i in 1..50){
                    if($proc.WaitForExit(60)){break}
                    $dlg=[HistoryTest]::GetLastActivePopup($hwnd)
                    if($dlg -and $dlg -ne $hwnd -and [HistoryTest]::GetDlgItem($dlg,7)){
                        $null=[HistoryTest]::PostMessage($dlg,273,7,0)
                        break
                    }
                }
            }
            if(!$proc.WaitForExit(3000)){throw "QA PID $($proc.Id) did not exit"}
            $proc.Dispose()
        }
    }
} finally {
    Remove-Item -LiteralPath $dir.FullName -Recurse -Force
}
