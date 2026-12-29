# Run from FW3 Design in PowerShell 7 at 100% DPI with the default inspector setting.
$ErrorActionPreference='Stop'
Add-Type @'
using System;
using System.Runtime.InteropServices;
public class DesignUIProbe {
 [DllImport("user32.dll",CharSet=CharSet.Unicode)]public static extern IntPtr FindWindowEx(IntPtr h,IntPtr prev,string cls,string name);
 [DllImport("user32.dll")]public static extern bool IsWindowVisible(IntPtr w);
 [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h,IntPtr z,int x,int y,int w,int ht,int flags);
 [DllImport("user32.dll")]public static extern bool PrintWindow(IntPtr h,IntPtr dc,uint flags);
 [DllImport("user32.dll")]public static extern bool GetWindowRect(IntPtr h,out Rect rect);
 public struct Rect {public int left,top,right,bottom;}
 public static IntPtr Dialog(int pid,int id){IntPtr found=IntPtr.Zero;EnumWindows((w,l)=>{int n;GetWindowThreadProcessId(w,out n);if(n==pid && GetDlgItem(w,id)!=IntPtr.Zero)found=w;return true;},IntPtr.Zero);return found;}
 public delegate bool Callback(IntPtr w,IntPtr l);
 [DllImport("user32.dll")]static extern bool EnumWindows(Callback cb,IntPtr l);
 [DllImport("user32.dll")]static extern int GetWindowThreadProcessId(IntPtr w,out int id);
 [DllImport("user32.dll",CharSet=CharSet.Unicode)]static extern int GetClassName(IntPtr w,System.Text.StringBuilder s,int n);
 public static IntPtr Find(int pid,string cls){
    IntPtr found=IntPtr.Zero;
    EnumWindows((w,l)=>{int id;GetWindowThreadProcessId(w,out id);if(id==pid){var b=new System.Text.StringBuilder(150);GetClassName(w,b,150);if(b.ToString()==cls)found=w;}return true;},IntPtr.Zero);
    return found;
 }
 [DllImport("user32.dll")]public static extern bool ShowWindow(IntPtr w,int n);
 [DllImport("user32.dll")]public static extern IntPtr GetDlgItem(IntPtr w,int id);
 [DllImport("user32.dll")]public static extern bool IsWindowEnabled(IntPtr w);
 [DllImport("user32.dll",CharSet=CharSet.Unicode)]public static extern int SendMessage(IntPtr w,int m,int wp,int lp);
 [DllImport("user32.dll",CharSet=CharSet.Unicode)]public static extern IntPtr SendMessage(IntPtr w,int m,int wp,string s); public static IntPtr SetWindowText(IntPtr w,string s){return SendMessage(w,12,0,s);}
 [DllImport("user32.dll",CharSet=CharSet.Unicode)]public static extern bool PostMessage(IntPtr w,int m,int wp,int lp);
}
'@
$c='build/Release/fw3design-cli.exe'
$file="build/design-check-$([guid]::NewGuid()).fw3design"
$doc=& $c new|& $c add - quadrilateral 270 140 160|& $c text - 1 '설비 A-08'
$null=$doc|& $c write - $file
$cmds=((Get-Content window.cpp -Raw).Split('enum Command : WORD {')[1].Split('};')[0] -split ',').Trim()
function Send-DesignAction([string]$name){$id=[array]::IndexOf($cmds,$name);if($id -lt 0){throw $name};$null=[DesignUIProbe]::PostMessage($h,273,200+$id,0);Start-Sleep -Milliseconds 370}
function Assert-DesignState($n,$count){
 Send-DesignAction save
 $sh=(Get-Content $file -Raw|ConvertFrom-Json).shapes
 "saved $($sh.Count) objects, $(@($sh|Where-Object text).Count) editable"
 if($sh.Count -ne $n -or @($sh|Where-Object text).Count -ne $count){throw 'incorrect document'}
}
$p=Start-Process 'build/Release/FW3Design.exe' -ArgumentList ('"'+(Resolve-Path $file).Path+'"') -WindowStyle Hidden -PassThru
try{
 for($k=0;$k -lt 35;$k++){Start-Sleep -Milliseconds 100;$h=[DesignUIProbe]::Find($p.Id,'FW3Design.Window');if($h -ne 0){break}}
 if(!$h){throw 'no window'}
 $null=[DesignUIProbe]::ShowWindow($h,4);Start-Sleep -Milliseconds 850

 function Get-Panel([int]$item) {
    for($i=0;$i -lt 25;$i++){ $v=[DesignUIProbe]::Dialog($p.Id,$item);if($v -ne 0){return $v};Start-Sleep -Milliseconds 80}
    throw "not found $item"
 }
 function Show-ToolPanel {
    Send-DesignAction designTools
    $d=Get-Panel 601
    Start-Sleep -Milliseconds 220
    return $d
 }
 function Save-ToolImage($d,$name){
    Add-Type -AssemblyName System.Drawing
    $r=New-Object DesignUIProbe+Rect;$null=[DesignUIProbe]::GetWindowRect($d,[ref]$r)
    $pic=[Drawing.Bitmap]::new($r.right-$r.left,$r.bottom-$r.top)
    $graphics=[Drawing.Graphics]::FromImage($pic);$dc=$graphics.GetHdc()
    $null=[DesignUIProbe]::PrintWindow($d,$dc,2);$graphics.ReleaseHdc($dc)
    $pic.Save((Join-Path $PWD "build/$name.png"));$pic.Dispose();$graphics.Dispose()
 }

 function Size-View($w,$ht){$null=[DesignUIProbe]::SetWindowPos($h,0,30,30,$w,$ht,20);Start-Sleep -Milliseconds 450}
 Size-View 1150 690
 
 $pane=[DesignUIProbe]::FindWindowEx($h,0,'Static','속성 패널')
 if(!$pane -or ![DesignUIProbe]::IsWindowVisible($pane)){throw 'inspector unavailable'}
 function Read-Saved{Send-DesignAction save; (Get-Content $file -Raw|ConvertFrom-Json).shapes}
 function Edit-Value($i,$value,$key=13){
   $field=[DesignUIProbe]::GetDlgItem($pane,1200+$i)
   $null=[DesignUIProbe]::PostMessage($field,513,1,655370);$null=[DesignUIProbe]::PostMessage($field,514,0,655370)
   Start-Sleep -Milliseconds 200
   $null=[DesignUIProbe]::SetWindowText($field,$value)
   $null=[DesignUIProbe]::PostMessage($field,256,$key,1)
   Start-Sleep -Milliseconds 250
 }
 function Press-Panel($name){
   $b=[DesignUIProbe]::GetDlgItem($pane,200+[Array]::IndexOf($cmds,$name))
   if(!$b -or ![DesignUIProbe]::IsWindowVisible($b) -or ![DesignUIProbe]::IsWindowEnabled($b)){throw $name}
   $null=[DesignUIProbe]::PostMessage($b,245,0,0);Start-Sleep -Milliseconds 400
 }
 Send-DesignAction selectAll
 Edit-Value 0 '135'
 $sh=Read-Saved;if($sh.vertices[0][0] -ne 135){throw "x: $($sh.vertices[0][0])"}
 Edit-Value 2 '90' 27
 $sh=Read-Saved;if($sh.vertices[1][0] -ne 295){throw 'escape'}
 Edit-Value 2 '90'
 $sh=Read-Saved;if($sh.vertices[1][0] -ne 225){throw 'width'}
 Send-DesignAction undo
 $sh=Read-Saved;if($sh.vertices[1][0] -ne 295){throw 'undo'}
 Press-Panel duplicateSelection
 Send-DesignAction selectAll
 Press-Panel alignLeft
 $sh=Read-Saved;if($sh.Count -ne 2 -or $sh[1].vertices[0][0] -ne $sh[0].vertices[0][0]){throw 'align'}
 Size-View 840 620;if([DesignUIProbe]::IsWindowVisible($pane)){throw 'small'}
 Size-View 1150 700;if(![DesignUIProbe]::IsWindowVisible($pane)){throw 'wide'}
 'inspector ok'
 
 Send-DesignAction undo
 Send-DesignAction undo
 
 Send-DesignAction toggleConsole
 $e=[DesignUIProbe]::GetDlgItem($h,154)
 function Get-ConsoleText {Add-Type -AssemblyName UIAutomationClient,UIAutomationTypes;[System.Windows.Automation.AutomationElement]::FromHandle($e).Current.Name}
 function Send-Key($key){$null=[DesignUIProbe]::PostMessage($e,256,$key,1);Start-Sleep -Milliseconds 250}
 $null=[DesignUIProbe]::SetWindowText($e,'s 120 130')
 Send-Key 13
 Send-DesignAction toggleConsole
 $null=[DesignUIProbe]::SetWindowText($e,'draft')
 Send-Key 38
 $result=Get-ConsoleText;"up $result"
 Send-Key 40
 if((Get-ConsoleText) -ne 'draft'){throw 'down'}
 Send-Key 38
 Send-Key 13
 Send-DesignAction save
 $a=(Get-Content $file -Raw|ConvertFrom-Json).shapes
 if($a.vertices[1][0]-$a.vertices[0][0] -ne 120){throw 'console'}
 if($result -ne 's 120 130'){throw 'up'}; 'console ok'
 
 Send-DesignAction findCommand
 $d=Get-Panel 701
 $field=[DesignUIProbe]::GetDlgItem($d,701)
 $list=[DesignUIProbe]::GetDlgItem($d,702)
 function Search-Keyword($word){$null=[DesignUIProbe]::SetWindowText($field,$word);Start-Sleep -Milliseconds 180;[DesignUIProbe]::SendMessage($list,395,0,0)}
 "pdf results $(Search-Keyword 'pdf')"; Save-ToolImage $d searchMini
 if((Search-Keyword '---zzz') -ne 0){throw 'no match'}
 if((Search-Keyword '세모') -ne 1){throw 'triangle alias'}
 $null=Search-Keyword '정렬'
 Save-ToolImage $d search
 $null=[DesignUIProbe]::PostMessage($field,256,40,1);Start-Sleep -Milliseconds 200
 if([DesignUIProbe]::SendMessage($list,392,0,0) -ne 1){throw 'keys'}
 $null=Search-Keyword '세모'
 $null=[DesignUIProbe]::PostMessage($field,256,13,1);Start-Sleep -Milliseconds 400
 Send-DesignAction save
 $a=(Get-Content $file -Raw|ConvertFrom-Json).shapes
 if($a.Count -ne 2 -or $a[1].type -ne 'triangle'){throw "insert $($a.Count) $($a[1].type)"}
 Send-DesignAction selectAll
 'command search ok'
 Send-DesignAction newDoc
 Size-View 1350 850
 Press-Panel insertSquare
 Save-ToolImage $h inspector-check
 Press-Panel toggleObjectLock
 $xField=[DesignUIProbe]::GetDlgItem($pane,1200)
 if([DesignUIProbe]::IsWindowVisible($xField)){throw 'locking should clear selection'}
 $canvas=[DesignUIProbe]::FindWindowEx($h,0,'FW3Design.Canvas','도형 캔버스')
 $rect=New-Object DesignUIProbe+Rect
 if(![DesignUIProbe]::GetWindowRect($canvas,[ref]$rect)){throw 'canvas'}
 # A newly inserted square is centred. At fit zoom its lock badge covers the centre.
 $xy=(([int](($rect.bottom-$rect.top)/2)) -shl 16) + [int](($rect.right-$rect.left)/2)
 $null=[DesignUIProbe]::PostMessage($canvas,513,1,$xy)
 $null=[DesignUIProbe]::PostMessage($canvas,514,0,$xy)
 Start-Sleep -Milliseconds 400
 if(![DesignUIProbe]::IsWindowVisible($xField) -or ![DesignUIProbe]::IsWindowEnabled($xField)){throw 'unlock badge'}
 Send-DesignAction toggleConsole
 if(![DesignUIProbe]::IsWindowVisible($pane)){throw 'console inspector'}
 Send-DesignAction toggleConsole
 $d=Show-ToolPanel
 Save-ToolImage $d properties-check
 'locked, console and F7 ok'
 }finally{if(!$p.HasExited){$p.Kill();$p.WaitForExit()};Remove-Item -LiteralPath $file}
