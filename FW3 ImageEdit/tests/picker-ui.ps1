param([string]$Package="$PSScriptRoot/../build/Release",[switch]$Probe,[switch]$Measure)
$ErrorActionPreference='Stop'
$dir=New-Item -ItemType Directory -Path "$PSScriptRoot/../build/picker-$([guid]::NewGuid().ToString('N'))"
$ctl=(Resolve-Path "$PSScriptRoot/../../FW3 CLI_Set/build/release/Release/fw3-control.exe").Path
$bin=(Resolve-Path $Package).Path
Add-Type -AssemblyName UIAutomationClient,UIAutomationTypes
Add-Type @'
using System;
using System.Runtime.InteropServices;
public static class PickerProbe {
    [DllImport("user32.dll",CharSet=CharSet.Unicode)]public static extern IntPtr FindWindowEx(IntPtr p,IntPtr a,string cls,IntPtr t);
    [DllImport("user32.dll")]public static extern IntPtr SendMessage(IntPtr h,int msg,int w,int l);
    [DllImport("user32.dll")]public static extern bool PostMessage(IntPtr h,int msg,int w,int l);
    [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr h,out uint process);
    [DllImport("kernel32.dll")] static extern uint GetCurrentThreadId();
    [DllImport("user32.dll")] static extern bool AttachThreadInput(uint a,uint b,bool attach);
    [DllImport("user32.dll")] static extern bool GetKeyboardState([Out]byte[] state);
    [DllImport("user32.dll")] static extern bool SetKeyboardState(byte[] state);
    // Only join the hidden editor started by this test. No desktop keystrokes.
    public static void ShiftKey(IntPtr h,int pid,int key){
        uint owner;
        uint target=GetWindowThreadProcessId(h,out owner),caller=GetCurrentThreadId();
        if(owner!=pid || !AttachThreadInput(caller,target,true))throw new Exception("Test input queue");
        try{
            byte[] saved=new byte[256];
            if(!GetKeyboardState(saved))throw new Exception("Read keyboard state");
            byte[] state=(byte[])saved.Clone();
            state[16]=state[160]=128;
            try{
                if(!SetKeyboardState(state))throw new Exception("Test key state");
                SendMessage(h,256,key,1);
            }finally{ SetKeyboardState(saved); }
        }finally{ AttachThreadInput(caller,target,false); }
    }
    [StructLayout(LayoutKind.Sequential)]public struct R {public int x,y,w,h;}
    [DllImport("user32.dll")]public static extern int GetDpiForWindow(IntPtr h);
    [DllImport("user32.dll")]public static extern bool GetClientRect(IntPtr h,out R r);
}
'@
function Select-Command([int]$id){$null=[PickerProbe]::SendMessage($main,273,$id,0)}
function Assert-Label([string]$pattern){
    $name=$element.Current.Name
    if($name -notmatch $pattern){throw "Expected $pattern, got $name"}
    $name
}
try{
    $path="$dir/picker.fw3edit"
    $null=& "$bin/fw3imgedit.exe" new 160 160 FF112233 $path layer-add:Tint fill:8099AABB 'stroke:1:FFDD1122:0,0'
    if($LASTEXITCODE){throw 'Fixture failed'}
    $merged=(& "$bin/fw3imgedit.exe" sample $path 80 80 2|ConvertFrom-Json).argb
    $proc=Start-Process "$bin/FW3ImageEdit.exe" -WindowStyle Hidden -ArgumentList ('"'+$path+'"') -PassThru
    Start-Sleep -Milliseconds 1300
    $main=[IntPtr](& $ctl attach $proc.Id info|ConvertFrom-Json).hwnd
    $view=[PickerProbe]::FindWindowEx($main,0,'FW3ImageEdit.Canvas',0)
    $rect=New-Object PickerProbe+R
    if(![PickerProbe]::GetClientRect($view,[ref]$rect)){throw 'No canvas'}
    $element=[Windows.Automation.AutomationElement]::FromHandle($view)
    $point=[int]($rect.w/2)+65536*[int]($rect.h/2)
    Select-Command 207
    if(![PickerProbe]::PostMessage($view,256,75,1)){throw 'Cannot post K'}
    $deadline=[datetime]::UtcNow.AddSeconds(3)
    while($element.Current.Name -notmatch '스포이드' -and [datetime]::UtcNow -lt $deadline){Start-Sleep -Milliseconds 10}
    Assert-Label '스포이드'
    Select-Command 641
    Select-Command 644
    Assert-Label '5 × 5 픽셀, 합성 이미지 샘플'
    $null=[PickerProbe]::SendMessage($view,513,1,$point)
    $null=[PickerProbe]::SendMessage($view,514,0,$point)
    Assert-Label "합성 이미지에서 추출 · 왼쪽 색 #$merged"
    Select-Command 640
    Select-Command 643
    Assert-Label '3 × 3 픽셀, 활성 레이어 샘플'
    $null=[PickerProbe]::SendMessage($view,516,2,$point)
    $null=[PickerProbe]::SendMessage($view,517,0,$point)
    Assert-Label '활성 레이어에서 추출 · 오른쪽 색 #8099AABB'
    Select-Command 642
    function Key([int]$code){$null=[PickerProbe]::SendMessage($view,256,$code,1)}
    Key 36
    if($Probe){$element.Current.Name;Key 13;$element.Current.Name;return}
    Assert-Label 'X 0, Y 0, #FFDD1122'
    Key 37
    Key 38
    Assert-Label 'X 0, Y 0, #FFDD1122'
    Key 13
    Assert-Label '활성 레이어에서 추출 · 왼쪽 색 #FFDD1122, X 0, Y 0'
    if([regex]::Matches($element.Current.Name,'#FFDD1122').Count -ne 1){throw 'Repeated sample'}
    Select-Command 641
    Assert-Label '합성 이미지 샘플, X 0, Y 0, #FFDD1122'
    Select-Command 640
    Key 39
    Assert-Label 'X 1, Y 0, #8099AABB'
    if($element.Current.Name -match '에서 추출'){throw 'Stale sample result'}
    [PickerProbe]::ShiftKey($view,$proc.Id,40)
    Assert-Label 'X 1, Y 10, #8099AABB'
    [PickerProbe]::ShiftKey($view,$proc.Id,13)
    Assert-Label '활성 레이어에서 추출 · 오른쪽 색 #8099AABB, X 1, Y 10'
    Key 35
    Key 39
    Key 40
    Assert-Label 'X 159, Y 159, #8099AABB'
    Select-Command 641
    Assert-Label "X 159, Y 159, #$merged"
    Key 36
    Select-Command 644
    $corner=(& "$bin/fw3imgedit.exe" sample $path 0 0 2|ConvertFrom-Json).argb
    Assert-Label "X 0, Y 0, #$corner"
    if($Measure){
        $times=foreach($i in 1..100){
            $watch=[Diagnostics.Stopwatch]::StartNew()
            Key 39
            if($element.Current.Name -notmatch "X $i, Y 0, #"){throw "Missed key $i"}
            $watch.Elapsed.TotalMilliseconds
        }
        $times=$times|Sort-Object
        "100 key-to-UIA reads median $($times[49]) p95 $($times[94]) max $($times[99]) ms"
    }
    Key 27
    if($element.Current.Name -match 'X [0-9]+, Y'){throw 'Stale keyboard marker'}
    Key 35
    $null=[PickerProbe]::SendMessage($view,512,0,$point)
    if($element.Current.Name -match 'X [0-9]+, Y'){throw 'Mouse failed to clear marker'}
    Select-Command 642
    Key 36
    foreach($i in 1..18){Select-Command 215}
    $pad=[int]([PickerProbe]::GetDpiForWindow($view)*10/96)
    $at=$pad+65536*$pad
    $null=[PickerProbe]::SendMessage($view,513,1,$at)
    $null=[PickerProbe]::SendMessage($view,514,0,$at)
    Assert-Label '합성 이미지에서 추출 · 왼쪽 색 #FFDD1122'
    Select-Command 308
    Key 36
    Select-Command 207
    if($element.Current.Name -match '에서 추출|X [0-9]+, Y'){throw 'Stale sample label'}
    $state=& $ctl attach $proc.Id canvas info|ConvertFrom-Json
    if(!$state -or $state.dirty -or $state.revision){throw 'Picking edited the document'}
}finally{
    if($main){$null=[PickerProbe]::PostMessage($main,16,0,0)}
    if($proc -and !$proc.WaitForExit(3000)){$proc.Kill();$proc.WaitForExit()}
    Remove-Item -LiteralPath $dir.FullName -Recurse -Force
}
