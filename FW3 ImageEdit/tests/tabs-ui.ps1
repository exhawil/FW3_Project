param([string]$Package="$PSScriptRoot/../build/Release")
$ErrorActionPreference='Stop'
Add-Type -AssemblyName UIAutomationClient,UIAutomationTypes
$dir=New-Item -ItemType Directory -Path ("$PSScriptRoot/../build/tab-test-"+[guid]::NewGuid().ToString('N'))
$ctl=(Resolve-Path "$PSScriptRoot/../../FW3 CLI_Set/build/release/Release/fw3-control.exe").Path
$cli=(Resolve-Path "$Package/fw3imgedit.exe").Path
Add-Type @'
using System;
using System.Runtime.InteropServices;
public static class EditOptionsTest {
[DllImport("user32.dll",CharSet=CharSet.Unicode)]public static extern IntPtr FindWindowEx(IntPtr parent,IntPtr after,string cls,IntPtr title);
[DllImport("user32.dll",CharSet=CharSet.Unicode,EntryPoint="SendMessageW")]public static extern int ReadRow(IntPtr list,int msg,int index,System.Text.StringBuilder text);
[DllImport("user32.dll")]public static extern IntPtr GetLastActivePopup(IntPtr h);
[DllImport("user32.dll")]public static extern bool EnumChildWindows(IntPtr p,Callback f,IntPtr param);
public delegate bool Callback(IntPtr h,IntPtr p);
[DllImport("user32.dll",CharSet=CharSet.Unicode)]static extern int GetClassName(IntPtr w,System.Text.StringBuilder b,int n);
[DllImport("user32.dll")]static extern uint GetWindowThreadProcessId(IntPtr w,IntPtr pid);
[DllImport("user32.dll")]static extern bool EnumThreadWindows(uint id,Callback f,IntPtr param);
public static IntPtr Find(IntPtr p,int id){
    IntPtr result=IntPtr.Zero;
    EnumThreadWindows(GetWindowThreadProcessId(p,IntPtr.Zero),(top,n)=>{
        EnumChildWindows(top,(h,v)=>{
            var b=new System.Text.StringBuilder(128);
            GetClassName(h,b,128);
            if(GetDlgCtrlID(h)==id&&b.ToString().ToUpperInvariant()=="LISTBOX")result=h;
            return true;
        },IntPtr.Zero);
        return true;
    },IntPtr.Zero);
    return result;
}
[DllImport("user32.dll")]public static extern int GetDlgCtrlID(IntPtr hwnd);
[DllImport("user32.dll")]public static extern IntPtr GetDlgItem(IntPtr p,int id);
[DllImport("user32.dll")]public static extern IntPtr SendMessage(IntPtr h,int m,int w,int l);
[DllImport("user32.dll")]public static extern bool PostMessage(IntPtr h,int m,int w,int l);
}
'@

$null=& $cli new 60 50 FF112233 "$dir/TabQA.fw3edit" layer-add:Marked fill:80AA2255 select-rect:replace:20,20,10,10 select-save:Here mask-set 'mask-properties:55,0'
$proc=Start-Process "$Package/FW3ImageEdit.exe" -WindowStyle Hidden -ArgumentList ('"'+$dir+'\TabQA.fw3edit"') -PassThru
try{
Start-Sleep -Milliseconds 1100
$hwnd=[IntPtr](& $ctl attach $proc.Id info|ConvertFrom-Json).hwnd
$layers=[EditOptionsTest]::Find($hwnd,401)
$history=[EditOptionsTest]::Find($hwnd,400)
if(!$hwnd -or $layers -eq 0 -or $history -eq 0){throw 'Missing controls'}
$view=[EditOptionsTest]::FindWindowEx($hwnd,0,'FW3ImageEdit.Canvas',0)
$length=[int][EditOptionsTest]::SendMessage($layers,394,0,0)
$row=[Text.StringBuilder]::new($length+1)
if([EditOptionsTest]::ReadRow($layers,393,0,$row) -lt 0 -or "$row" -notmatch 'Marked.*마스크 꺼짐.*농도 55%'){throw "Layer description $row"}
foreach($option in @(@(207,'브러시 .+ \d+ 픽셀'),@(722,'타원'),@(723,'채운 사각형'),@(230,'그라데이션'),@(650,'그라데이션 방사형'))){
    $null=[EditOptionsTest]::SendMessage($hwnd,273,$option[0],0)
    $name=[System.Windows.Automation.AutomationElement]::FromHandle($view).Current.Name
    if($name -notmatch ($option[1]+'.*Marked.*마스크 꺼짐.*농도 55%')){throw "Command $($option[0]) canvas description $name"}
}
'Canvas tool options and mask descriptions matched.'
function Assert-Panels([int]$expectedTab){
    Start-Sleep -Milliseconds 300
    $info=& $ctl attach $proc.Id canvas info|ConvertFrom-Json
    $rows=[int][EditOptionsTest]::SendMessage($layers,395,0,0)
    $entries=[int][EditOptionsTest]::SendMessage($history,395,0,0)
    if($info.tab -ne $expectedTab -or $info.layers -ne $rows -or $entries -ne (3-$expectedTab)){
        throw "Tab $expectedTab expected. Canvas $info, layer list $rows, history $entries"
    }
}
$null=[EditOptionsTest]::SendMessage($hwnd,273,1400,0)
Assert-Panels 1
$null=[EditOptionsTest]::SendMessage($hwnd,273,217,0)
$null=[EditOptionsTest]::SendMessage($view,256,35,1)
if([Windows.Automation.AutomationElement]::FromHandle($view).Current.Name -notmatch 'X 59, Y 49'){throw 'No picker point on first tab'}
$null=[EditOptionsTest]::PostMessage($hwnd,273,204,0)
Start-Sleep -Milliseconds 300
$dlg=[EditOptionsTest]::GetLastActivePopup($hwnd)
if($dlg -eq $hwnd -or !$dlg){throw 'No new dialog'}
$null=[EditOptionsTest]::PostMessage($dlg,273,1,0)
Assert-Panels 2
if([Windows.Automation.AutomationElement]::FromHandle($view).Current.Name -match 'X 59, Y 49'){throw 'Stale picker point on new tab'}
foreach($step in @(@(1382,1),@(1382,2),@(1381,1))){
    $null=[EditOptionsTest]::SendMessage($hwnd,273,$step[0],0)
    Assert-Panels $step[1]
}
'Document tabs, layer rows and history rows matched after switching and closing.'
}finally{
 if($hwnd){$null=[EditOptionsTest]::PostMessage($hwnd,16,0,0);$null=$proc.WaitForExit(1800)}
 if(!$proc.HasExited){$proc.Kill();$proc.WaitForExit()}
 Remove-Item -LiteralPath "$dir/TabQA.fw3edit"
 Remove-Item -LiteralPath $dir.FullName
}
