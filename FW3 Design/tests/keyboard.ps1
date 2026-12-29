# Run from FW3 Design in an interactive PowerShell 7 desktop session.
$ErrorActionPreference='Stop'
Add-Type @'
using System;
using System.Runtime.InteropServices;
public class DesignCheckNative {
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
$file="build/uitext-$([guid]::NewGuid()).fw3design"
$doc=& $c new|& $c add - quadrilateral 20 20 220|& $c text - 1 '설비 A-08'
$null=$doc|& $c write - $file
$cmds=((Get-Content window.cpp -Raw).Split('enum Command : WORD {')[1].Split('};')[0] -split ',').Trim()
function Send-DesignAction([string]$name){$id=[array]::IndexOf($cmds,$name);if($id -lt 0){throw $name};$null=[DesignCheckNative]::PostMessage($h,273,200+$id,0);Start-Sleep -Milliseconds 370}
function Assert-DesignState($n,$count){
 Send-DesignAction save
 $sh=(Get-Content $file -Raw|ConvertFrom-Json).shapes
 "saved $($sh.Count) objects, $(@($sh|Where-Object text).Count) editable"
 if($sh.Count -ne $n -or @($sh|Where-Object text).Count -ne $count){throw 'incorrect document'}
}
$p=Start-Process 'build/Release/FW3Design.exe' -ArgumentList ('"'+(Resolve-Path $file).Path+'"') -WindowStyle Hidden -PassThru
try{
 for($k=0;$k -lt 35;$k++){Start-Sleep -Milliseconds 100;$h=[DesignCheckNative]::Find($p.Id,'FW3Design.Window');if($h -ne 0){break}}
 if(!$h){throw 'no window'}
 $null=[DesignCheckNative]::ShowWindow($h,4);Start-Sleep -Milliseconds 850
 Send-DesignAction selectAll
 function Get-Panel([int]$item) {
    for($i=0;$i -lt 25;$i++){ $v=[DesignCheckNative]::Dialog($p.Id,$item);if($v -ne 0){return $v};Start-Sleep -Milliseconds 80}
    throw "not found $item"
 }
 function Show-ToolPanel {
    Send-DesignAction designTools
    $d=Get-Panel 601
    Start-Sleep -Milliseconds 220
    return $d
 }
 function Press-Item($d,$item){$null=[DesignCheckNative]::PostMessage($d,273,$item,0);Start-Sleep -Milliseconds 390}
 function Set-Field($d,$item,$text){$null=[DesignCheckNative]::SetWindowText([DesignCheckNative]::GetDlgItem($d,$item),$text)}
 function Read-Design {Send-DesignAction save;return (Get-Content $file -Raw|ConvertFrom-Json).shapes}
 $null=[DesignCheckNative]::PostMessage($h,256,118,1);$d=Get-Panel 601;Start-Sleep -Milliseconds 300

 Add-Type @'
using System;
using System.Runtime.InteropServices;
public class DesignCheckAcc {
 [DllImport("oleacc.dll")]public static extern int AccessibleObjectFromWindow(IntPtr h,uint id,ref Guid iid,[MarshalAs(UnmanagedType.IDispatch)]out object o);
 public static string Name(IntPtr h){
 Guid id=new Guid("618736E0-3C3D-11CF-810C-00AA00389B71"); object a;
 int hr=AccessibleObjectFromWindow(h,0xfffffffc,ref id,out a);
 if(hr<0)return "err "+hr;
 return (string)a.GetType().InvokeMember("accName",System.Reflection.BindingFlags.GetProperty,null,a,new object[]{0});}
}
'@

 Add-Type -AssemblyName UIAutomationClient,UIAutomationTypes
 function Read-Name($dlg,$id){[System.Windows.Automation.AutomationElement]::FromHandle([DesignCheckNative]::GetDlgItem($dlg,$id)).Current.Name}
 $names=foreach($id in (610..616+650..653+665..668+642..645+608+618)){[DesignCheckAcc]::Name([DesignCheckNative]::GetDlgItem($d,$id))}
 $names -join ','
 if(($names|Sort-Object -Unique).Count -ne 21 -or $names[0] -ne '가로 위치 X'){throw 'names'}

 Set-Field $d 610 "30";Set-Field $d 615 "4"
 Press-Item $d 617
 $a=Read-Design;if($a.strokeWidth -ne 4 -or $a.vertices[0][0] -ne 30){throw 'prop'}
 'prop ok'
 $d=Show-ToolPanel;Press-Item $d 602
 $a=Read-Design;if($a.Count -ne 2 -or $a[1].instanceOf -ne 1){throw 'instance'}
 Send-DesignAction selectNext
 $d=Show-ToolPanel;Set-Field $d 615 '7';Press-Item $d 617
 $a=Read-Design;if ($a[1].strokeWidth -ne 7 -or $a[0].strokeWidth -ne 7){throw 'linked propagation'}
 Send-DesignAction undo
 $a=Read-Design;if ($a[1].strokeWidth -ne 4 -or $a[0].strokeWidth -ne 4){throw 'linked undo'}
 Send-DesignAction redo
 $a=Read-Design;if ($a[1].strokeWidth -ne 7 -or $a[0].strokeWidth -ne 7){throw 'linked redo'}
 'linked undo/redo ok'
 Send-DesignAction undo
 Send-DesignAction undo;Assert-DesignState 1 1
 Send-DesignAction redo;Assert-DesignState 2 2
 Send-DesignAction undo
 $d=Show-ToolPanel; Press-Item $d 631
 $node=Get-Panel 632;Press-Item $node 635
 $v=[DesignCheckNative]::GetDlgItem($node,632)
 function Step-Node($key){$null=[DesignCheckNative]::PostMessage($v,256,$key,1);Start-Sleep -Milliseconds 140;Read-Name $node 632}
 Read-Name $node 632
 Step-Node 34
 Step-Node 33
 Step-Node 32
 $moved=Step-Node 39
 $moved
 if($moved -notmatch '시작 제어점.*104\.333'){throw 'node name'}
 Step-Node 37
 Step-Node 36

 Press-Item $node 633;Press-Item $node 1
 $a=Read-Design;if($a.bezier[0].Count -ne 5){throw 'node'}
 'node ok'
 $d=Show-ToolPanel;Set-Field $d 642 'start';Set-Field $d 643 'button';Set-Field $d 645 '시작';Press-Item $d 646
 $a=Read-Design;if($a.role -ne 'button'){throw 'meta'}
 'meta ok'
 $d=Show-ToolPanel;Set-Field $d 665 '2';Set-Field $d 666 '1';Press-Item $d 621
 Assert-DesignState 2 2
 Send-DesignAction selectAll
 $d=Show-ToolPanel;Press-Item $d 606
 $a=Read-Design;if($a[1].pin.parent -ne 1){throw 'pin'}
 'pin ok'
 Send-DesignAction selectNext
 $d=Show-ToolPanel;Set-Field $d 610 '51';Press-Item $d 617
 $a=Read-Design;if ($a[1].contoursOf -ne 1 -or $a[1].bounds.left -ne 51){throw 'pin move'}
 Send-DesignAction undo
 $a=Read-Design;if ($a[1].bounds.left -ne 30){throw 'pin undo'}
 'pin move undo ok'
 Send-DesignAction undo;Send-DesignAction selectAll
 $d=Show-ToolPanel;Press-Item $d 638
 Assert-DesignState 1 1
 'bool ok'
}finally{if(!$p.HasExited){$p.Kill();$p.WaitForExit()};Remove-Item -LiteralPath $file}
