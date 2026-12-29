param([ValidateRange(0,20)][int]$Runs=0,[switch]$Reverse,[string[]]$Formats=@('fw3edit','png','jpg','bmp','tiff'))
$ErrorActionPreference='Stop'
$root=New-Item -ItemType Directory -Path "$PSScriptRoot/../build/open-$([guid]::NewGuid().ToString('N'))"
$ctl=(Resolve-Path "$PSScriptRoot/../../FW3 CLI_Set/build/release/Release/fw3-control.exe").Path
$bin="$PSScriptRoot/../build"
$cli="$bin/pre-open49/fw3imgedit.exe"
Add-Type -AssemblyName UIAutomationClient,UIAutomationTypes
Add-Type @'
using System;
using System.Runtime.InteropServices;
public static class OpenProbe {
    [DllImport("user32.dll",CharSet=CharSet.Unicode)]static extern IntPtr FindWindowEx(IntPtr parent,IntPtr after,string cls,IntPtr title);
    [DllImport("user32.dll")]static extern uint GetWindowThreadProcessId(IntPtr h,out uint id);
    [DllImport("user32.dll")]public static extern bool PostMessage(IntPtr h,int msg,int w,int l);
    [DllImport("user32.dll",CharSet=CharSet.Unicode)]static extern int GetWindowText(IntPtr h,System.Text.StringBuilder b,int size);
    public static IntPtr Canvas(uint id,out IntPtr window) {
        window=IntPtr.Zero;
        while((window=FindWindowEx(IntPtr.Zero,window,"FW3ImageEdit.Window",IntPtr.Zero))!=IntPtr.Zero){
            uint pid;
            GetWindowThreadProcessId(window,out pid);
            if(pid==id)return FindWindowEx(window,IntPtr.Zero,"FW3ImageEdit.Canvas",IntPtr.Zero);
        }
        return IntPtr.Zero;
    }
    public static string Name(IntPtr h){
        var b=new System.Text.StringBuilder(512);
        GetWindowText(h,b,b.Capacity);
        return b.ToString();
    }
}
'@
function Measure-Open([string]$build,[string]$path,[string]$mode){
    $timer=[Diagnostics.Stopwatch]::StartNew()
    $proc=Start-Process "$bin/$build/FW3ImageEdit.exe" -WindowStyle Hidden -ArgumentList ('"'+$path+'"') -PassThru
    $window=[IntPtr]::Zero
    try{
        do{
            $view=[OpenProbe]::Canvas($proc.Id,[ref]$window)
            if($proc.HasExited -or $timer.ElapsedMilliseconds -gt 15000){throw 'No canvas'}
            if($view -eq [IntPtr]::Zero){Start-Sleep -Milliseconds 2}
        }until($view -ne [IntPtr]::Zero)
        if($mode -in 'cancel','close'){
            while([OpenProbe]::Name($view) -notmatch 'Esc 취소'){
                if($timer.ElapsedMilliseconds -gt 6000){throw "Missing status $([OpenProbe]::Name($view))"}
                Start-Sleep -Milliseconds 2
            }
            Start-Sleep -Milliseconds 15
            $timer.Restart()
            if($mode -eq 'close'){
                $null=[OpenProbe]::PostMessage($window,16,0,0)
                if(!$proc.WaitForExit(5000) -or $proc.ExitCode){throw 'Close during open failed'}
                return $timer.Elapsed.TotalMilliseconds
            }
            if(![OpenProbe]::PostMessage($view,256,27,1)){throw 'Esc failed'}
            while([OpenProbe]::Name($view) -notmatch '열기 취소됨'){
                if($timer.ElapsedMilliseconds -gt 5000){throw "Not cancelled $([OpenProbe]::Name($view))"}
                Start-Sleep -Milliseconds 1
            }
            $elapsed=$timer.Elapsed.TotalMilliseconds
            $state=& $ctl attach $proc.Id canvas info|ConvertFrom-Json
            $label=[Windows.Automation.AutomationElement]::FromHandle($view).Current.Name
            if(!$state -or $state.tabs -or $state.width -or $state.busy -or $label -notmatch '열기 취소됨'){throw "Cancelled file published $state $label"}
            return $elapsed
        }
        while([OpenProbe]::Name($view) -notmatch '4320 × 7680'){
            if($timer.ElapsedMilliseconds -gt 20000){throw "Open failed $([OpenProbe]::Name($view))"}
            Start-Sleep -Milliseconds 3
        }
        $elapsed=$timer.Elapsed.TotalMilliseconds
        if($mode -eq 'hash'){
            $null=& $ctl attach $proc.Id canvas snapshot "$root/$build.png"
            if($LASTEXITCODE){throw 'Snapshot failed'}
            $hash=(Get-FileHash "$root/$build.png").Hash
            Remove-Item -LiteralPath "$root/$build.png"
            return $hash
        }
        return $elapsed
    }finally{
        if(!$proc.HasExited -and $window -ne [IntPtr]::Zero){$null=[OpenProbe]::PostMessage($window,16,0,0)}
        if(!$proc.WaitForExit(4000)){$proc.Kill();$proc.WaitForExit()}
        $proc.Dispose()
    }
}
try{
    $src="$root/test.fw3edit"
    $null=& $cli new 4320 7680 FF14536D $src gradient:linear:FF213549:FFF5A863:0,0,4319,7679 layer-add:Wash fill:80505152 select-ellipse:replace:240,800,3800,6100 mask-from-selection:48 select-clear
    if($LASTEXITCODE){throw 'Fixture failed'}
    foreach($ext in $Formats){
        $path="$root/test.$ext"
        if($ext -ne 'fw3edit'){
            $null=& $cli export $src $path
            if($LASTEXITCODE){throw 'Export failed'}
        }
        $cancel=Measure-Open Release $path cancel
        $close=Measure-Open Release $path close
        "$ext Esc $cancel ms, close $close ms"
        $a=Measure-Open pre-open49 $path hash
        $b=Measure-Open Release $path hash
        if($a -ne $b){throw "Canvas changed for $ext"}
        "$ext canvas bytes matched"
        if(!$Runs){continue}
        $samples=@{0=@();1=@()}
        for($i=0;$i -lt $Runs;++$i){
            $first=($i+[int]$Reverse.IsPresent)%2
            foreach($j in $first,(1-$first)){
                $samples[$j]+=Measure-Open @('pre-open49','Release')[$j] $path time
            }
        }
        foreach($j in 0,1){"$ext build $j startup to canvas median $(($samples[$j]|Sort-Object)[[int][math]::Floor($Runs/2)]) ms"}
    }
}finally{Remove-Item -LiteralPath $root.FullName -Recurse -Force}
