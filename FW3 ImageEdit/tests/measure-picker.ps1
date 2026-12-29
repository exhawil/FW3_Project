param([string]$Baseline="$PSScriptRoot/../build/final69/package",[string]$Candidate="$PSScriptRoot/../build/Release",[switch]$Probe,[switch]$Reverse,[switch]$ActualSize,[ValidateRange(1,100)][int]$Cycles=1)
$ErrorActionPreference='Stop'
$ctl=(Resolve-Path "$PSScriptRoot/../../FW3 CLI_Set/build/release/Release/fw3-control.exe").Path
Add-Type -AssemblyName UIAutomationClient,UIAutomationTypes
Add-Type @"
using System;
using System.Runtime.InteropServices;
public static class PickerFrames {
    [DllImport("user32.dll",CharSet=CharSet.Unicode)]public static extern IntPtr FindWindowEx(IntPtr p,IntPtr a,string cls,IntPtr t);
    [DllImport("user32.dll")]public static extern IntPtr SendMessage(IntPtr h,int msg,int w,int l);
    [DllImport("user32.dll")]public static extern bool PostMessage(IntPtr h,int msg,int w,int l);
    [DllImport("user32.dll")]public static extern bool GetUpdateRect(IntPtr h,out Rect r,bool erase);
    [StructLayout(LayoutKind.Sequential)]public struct Rect { public int x,y,right,bottom; }
    [DllImport("user32.dll")]public static extern bool GetWindowRect(IntPtr h,out Rect r);
    [DllImport("user32.dll")]public static extern bool SetWindowPos(IntPtr h,IntPtr after,int x,int y,int w,int z,int flags);
    [DllImport("user32.dll")]public static extern bool RedrawWindow(IntPtr h,IntPtr rect,IntPtr region,int flags);
    [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr h,out uint process);
    [DllImport("kernel32.dll")] static extern uint GetCurrentThreadId();
    [DllImport("user32.dll")] static extern bool AttachThreadInput(uint a,uint b,bool attach);
    [DllImport("user32.dll")] static extern bool GetKeyboardState([Out]byte[] state);
    [DllImport("user32.dll")] static extern bool SetKeyboardState(byte[] state);
    // SendMessage alone does not specify the target queue's modifier state.
    // Set it only on the two test threads, restoring it before detaching.
    public static void Arrow(IntPtr h,int pid,int key){
        uint owner;
        uint target=GetWindowThreadProcessId(h,out owner),caller=GetCurrentThreadId();
        if(owner!=pid || !AttachThreadInput(caller,target,true))throw new Exception("Test input queue");
        try{
            byte[] saved=new byte[256];
            if(!GetKeyboardState(saved))throw new Exception("Read keyboard state");
            try{
                if(!SetKeyboardState(new byte[256]))throw new Exception("Clear test modifiers");
                SendMessage(h,256,key,1);
            }finally{SetKeyboardState(saved);}
        }finally{AttachThreadInput(caller,target,false);}
    }
    public static long Paint(IntPtr view){
        Rect rect;
        bool pending=GetUpdateRect(view,out rect,false);
        if(!RedrawWindow(view,IntPtr.Zero,IntPtr.Zero,256)) throw new Exception("Redraw failed");
        return pending?(long)(rect.right-rect.x)*(rect.bottom-rect.y):0;
    }
}
"@
$apps=@((Resolve-Path $Baseline).Path,(Resolve-Path $Candidate).Path)
$doc="$PSScriptRoot/../build/picker-frame-$([guid]::NewGuid()).png"
try {
    $samples=foreach($x in 1..100){'stroke:1:FF{0:X2}387A:{0},0' -f $x}
    & "$Baseline/fw3imgedit.exe" new 4320 7680 FF102030 $doc gradient:linear:FF123456:FFABDDEF:0,0,4319,7679 @samples|Out-Null
    if($LASTEXITCODE){throw 'Fixture failed'}
    $order=if($Probe){0}elseif($Reverse){1,0}else{0,1}
    foreach($i in $order){
        $proc=Start-Process "$($apps[$i])/FW3ImageEdit.exe" -WindowStyle Hidden -ArgumentList ('"'+$doc+'"') -PassThru
        $main=0
        $moved=$false
        try {
            $limit=[datetime]::UtcNow.AddSeconds(15)
            do {
                Start-Sleep -Milliseconds 200
                $info=& $ctl attach $proc.Id canvas info 2>$null|ConvertFrom-Json
            }until(($info.width -eq 4320 -and !$info.busy) -or [datetime]::UtcNow -gt $limit)
            if($info.width -ne 4320){throw 'No image'}
            $main=[IntPtr](& $ctl attach $proc.Id info|ConvertFrom-Json).hwnd
            $old=New-Object PickerFrames+Rect
            if(![PickerFrames]::GetWindowRect($main,[ref]$old)){throw 'Window location'}
            $moved=[PickerFrames]::SetWindowPos($main,0,-24000,-24000,0,0,85)
            if(!$moved){throw 'Cannot show test window offscreen'}
            Start-Sleep -Milliseconds 350
            $view=[PickerFrames]::FindWindowEx($main,0,'FW3ImageEdit.Canvas',0)
            $element=[Windows.Automation.AutomationElement]::FromHandle($view)
            $zoom=if($ActualSize){309}else{308}
            foreach($cmd in 217,641,642,$zoom){$null=[PickerFrames]::SendMessage($main,273,$cmd,0)}
            $null=[PickerFrames]::SendMessage($view,256,36,1)
            $null=[PickerFrames]::SendMessage($view,15,0,0)
            Start-Sleep -Milliseconds 200
            $name=$element.Current.Name
            if($name -notmatch 'X 0, Y 0,' -or ($ActualSize -and $name -notmatch '100%')){throw "Unexpected initial position $name"}
            $null=[PickerFrames]::Paint($main)
            $frames=0L
            $pixels=0L
            $proc.Refresh()
            $cpu=$proc.TotalProcessorTime
            $times=foreach($step in 1..(100*$Cycles)){
                $n=($step-1)%200
                $x=if($n -lt 100){$n+1}else{199-$n}
                $key=if($n -lt 100){39}else{37}
                $expected="X $x, Y 0, #FF$($x.ToString('X2'))387A"
                if(!$x){$expected='X 0, Y 0, #FF123456'}
                $watch=[Diagnostics.Stopwatch]::StartNew()
                [PickerFrames]::Arrow($view,$proc.Id,$key)
                $area=[PickerFrames]::Paint($view)
                if($area){$frames++;$pixels+=$area}
                $null=[PickerFrames]::Paint($main)
                $label=$element.Current.Name
                if(!$label.Contains($expected)){throw "Missing $expected in $label"}
                $watch.Elapsed.TotalMilliseconds
            }
            $proc.Refresh()
            $totalCpu=($proc.TotalProcessorTime-$cpu).TotalMilliseconds
            $info=& $ctl attach $proc.Id canvas info | ConvertFrom-Json
            if(!$info -or $info.dirty -or $info.revision){throw 'Sampling changed the document'}
            $times=$times|Sort-Object
            # The UI thread may service paint before GetUpdateRect, so report only observed requests.
            $half=50*$Cycles
            [pscustomobject]@{Build=$i;Inputs=$times.Count;PendingPaints=$frames;UpdatePixels=$pixels;Ms=($times[$half-1]+$times[$half])/2;P95=$times[95*$Cycles-1];Max=$times[-1];CPU=$totalCpu;Name=$name}
        }finally{
            if($moved){$null=[PickerFrames]::SetWindowPos($main,0,$old.x,$old.y,0,0,149)}
            if($main){$null=[PickerFrames]::PostMessage($main,16,0,0)}
            if(!$proc.WaitForExit(3000)){$proc.Kill();$proc.WaitForExit()}
        }
    }
}finally{if(Test-Path -LiteralPath $doc){Remove-Item -LiteralPath $doc}}
