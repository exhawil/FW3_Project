param([Parameter(Mandatory)][string]$Baseline,
      [Parameter(Mandatory)][string]$Document,
      [string]$Candidate="$PSScriptRoot/../build/Release/FW3Design.exe")
$ErrorActionPreference='Stop'
Add-Type @'
using System;
using System.Runtime.InteropServices;
public class StartupProbe {
 [DllImport("user32.dll", CharSet=CharSet.Unicode)]public static extern int GetWindowText(IntPtr h,System.Text.StringBuilder b,int n);
 [DllImport("user32.dll")]public static extern IntPtr SendMessageTimeout(IntPtr h,int m,int w,int l,int flags,int ms,out IntPtr r);
 public delegate bool Callback(IntPtr w,IntPtr l);
 [DllImport("user32.dll")]static extern bool EnumWindows(Callback cb,IntPtr l);
 [DllImport("user32.dll")]static extern int GetWindowThreadProcessId(IntPtr w,out int id);
 [DllImport("user32.dll",CharSet=CharSet.Unicode)]static extern int GetClassName(IntPtr w,System.Text.StringBuilder s,int n);
 public static IntPtr Find(int pid,string cls){
    IntPtr found=IntPtr.Zero;
    EnumWindows((w,l)=>{int id;GetWindowThreadProcessId(w,out id);if(id==pid){var b=new System.Text.StringBuilder(150);GetClassName(w,b,150);if(b.ToString()==cls)found=w;}return true;},IntPtr.Zero);
    return found;
 }

}
'@
function Measure-Open($exe,$path) {
 $info=[Diagnostics.ProcessStartInfo]::new((Resolve-Path $exe).Path)
 $info.UseShellExecute=$true;$info.WindowStyle='Hidden'
 if($path){$info.Arguments='"'+(Resolve-Path $path).Path+'"'}
 $title=[Text.StringBuilder]::new(256)
 $start=[Diagnostics.Stopwatch]::StartNew()
 $p=[Diagnostics.Process]::Start($info)
 try{
 do{$w=[StartupProbe]::Find($p.Id,'FW3Design.Window')
 if($w -ne 0){$null=[StartupProbe]::GetWindowText($w,$title,256);if($title.ToString().Contains('— FW3 Design')){break}}
 if($p.HasExited -or $start.ElapsedMilliseconds -gt 12000){throw "no title $title"}
 Start-Sleep -Milliseconds 3}while($true)
 $r=[IntPtr]::Zero;if(![StartupProbe]::SendMessageTimeout($w,0,0,0,2,5000,[ref]$r)){throw 'timeout'}
 $start.Stop();$p.Refresh()
 [PSCustomObject]@{app=$exe;doc=$path;ms=$start.ElapsedMilliseconds;peakMB=[math]::Round($p.PeakWorkingSet64/1MB,1);cpu=$p.TotalProcessorTime.TotalMilliseconds}
 }finally{if(!$p.HasExited){$p.Kill();$p.WaitForExit()};$p.Dispose()}
}

# Interleave identical launch modes, use the ninth-sample median.
foreach($path in '',$Document){ $stats=foreach($i in 1..9){foreach($exe in $Baseline,$Candidate){Measure-Open $exe $path}};
 foreach($g in ($stats|Group-Object app)) {"$path $($g.Name) ms=$(($g.Group.ms|Sort-Object)[4]) cpu=$(($g.Group.cpu|Sort-Object)[4]) peakMB=$(($g.Group.peakMB|Sort-Object)[4])"}}
