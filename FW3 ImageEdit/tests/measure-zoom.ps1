param(
    [string]$Baseline="$PSScriptRoot/../build/perf-base/FW3ImageEdit.exe",
    [string]$Candidate="$PSScriptRoot/../build/Release/FW3ImageEdit.exe"
)
$ErrorActionPreference='Stop'
$ctl=(Resolve-Path "$PSScriptRoot/../../FW3 CLI_Set/build/release/Release/fw3-control.exe").Path
$cli=(Resolve-Path "$PSScriptRoot/../build/Release/fw3imgedit.exe").Path
Add-Type -AssemblyName UIAutomationClient,UIAutomationTypes
Add-Type @'
using System;
using System.Diagnostics;
using System.Runtime.InteropServices;
public static class ZoomMeasure {
    [DllImport("user32.dll",CharSet=CharSet.Unicode)] public static extern IntPtr FindWindowEx(IntPtr p,IntPtr a,string cls,IntPtr t);
    [DllImport("user32.dll")] public static extern IntPtr SendMessage(IntPtr h,int m,int w,int l);
    [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h,int m,int w,int l);
    public static double[] Measure(IntPtr h){
        var ms=new double[200];
        for(int i=-20;i<ms.Length;i++){
            long start=Stopwatch.GetTimestamp();
            SendMessage(h,273,(i&1)==0?215:213,0);
            if(i>=0)ms[i]=(Stopwatch.GetTimestamp()-start)*1000.0/Stopwatch.Frequency;
        }
        return ms;
    }
}
'@
$src=Join-Path ([IO.Path]::GetTempPath()) ("zoom-"+[guid]::NewGuid().ToString('N')+".fw3edit")
try{
    $null=& $cli new 3840 2160 FF445577 $src layer-add:Portrait fill:80EEFFFF select-rect:replace:20,20,120,80 select-save:Face mask-set select-clear layer-lock:1
    if($LASTEXITCODE){throw 'Fixture creation failed'}
    foreach($run in 0..7){
        foreach($index in ($run%2),(1-$run%2)){
            $path=@($Baseline,$Candidate)[$index]
            $proc=Start-Process $path -ArgumentList ('"'+$src+'"') -WindowStyle Hidden -PassThru
            $main=0
            try{
                $deadline=[datetime]::Now.AddSeconds(10)
                do {
                    Start-Sleep -Milliseconds 100
                    $state=& $ctl attach $proc.Id canvas info 2>$null |ConvertFrom-Json
                }until(($state.width -eq 3840 -and !$state.busy) -or [datetime]::Now -gt $deadline)
                if($state.width -ne 3840){throw 'Fixture not loaded'}
                $main=[IntPtr](& $ctl attach $proc.Id info|ConvertFrom-Json).hwnd
                $view=[ZoomMeasure]::FindWindowEx($main,0,'FW3ImageEdit.Canvas',0)
                if(!$view){throw 'Canvas missing'}
                $null=[ZoomMeasure]::SendMessage($main,273,309,0)
                $null=[ZoomMeasure]::SendMessage($main,273,207,0)
                $data=[ZoomMeasure]::Measure($main)|Sort-Object
                if($run){
                    [pscustomobject]@{Run=$run;Build=@('Baseline','Candidate')[$index];MedianMs=$data[99];P95Ms=$data[189];MaxMs=$data[199]}
                }
                if($index -eq 1 -and $run -eq 1){
                    $null=[ZoomMeasure]::PostMessage($view,256,80,1)
                    Start-Sleep -Milliseconds 150
                    $name=[System.Windows.Automation.AutomationElement]::FromHandle($view).Current.Name
                    if($name -notmatch '연필.*Portrait.*잠김.*마스크.*3840.*2160.*100%'){throw "Unexpected UIA name $name"}
                    $null=[ZoomMeasure]::SendMessage($main,273,1400,0)
                    $null=[ZoomMeasure]::SendMessage($main,273,215,0)
                    Start-Sleep -Milliseconds 180
                    $name=[System.Windows.Automation.AutomationElement]::FromHandle($view).Current.Name
                    if($name -notmatch '선택 120 × 80.*125%'){throw "Missing selection/zoom $name"}
                }
            } finally {
                if($main){$null=[ZoomMeasure]::PostMessage($main,16,0,0);$null=$proc.WaitForExit(1500)}
                if(!$proc.HasExited){$proc.Kill();$proc.WaitForExit()}
            }
        }
    }
} finally {Remove-Item -LiteralPath $src -ErrorAction SilentlyContinue}
