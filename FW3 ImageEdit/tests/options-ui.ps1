param([string]$Package="$PSScriptRoot/../build/Release",[switch]$Probe,[switch]$Measure)
$ErrorActionPreference='Stop'
$ctl=(Resolve-Path "$PSScriptRoot/../../FW3 CLI_Set/build/release/Release/fw3-control.exe").Path
Add-Type -AssemblyName UIAutomationClient,UIAutomationTypes
Add-Type @"
using System;
using System.Runtime.InteropServices;
public static class OptionTest {
[DllImport("user32.dll",EntryPoint="GetWindowLongW")] public static extern int GetWindowLong(IntPtr h,int id);
[DllImport("user32.dll",CharSet=CharSet.Unicode)] public static extern IntPtr SendMessage(IntPtr h,int m,int w,int l);
[DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h,int m,int w,int l);
[DllImport("user32.dll",CharSet=CharSet.Unicode,EntryPoint="SendMessageW")] public static extern IntPtr Set(IntPtr h,int m,int w,string l);
[DllImport("user32.dll",CharSet=CharSet.Unicode)] public static extern IntPtr FindWindowEx(IntPtr p,IntPtr a,string cls,IntPtr title);
[DllImport("user32.dll")] public static extern IntPtr GetDlgItem(IntPtr p,int id);
[DllImport("user32.dll")] static extern int GetWindowThreadProcessId(IntPtr h,IntPtr p);
[DllImport("user32.dll")] static extern bool GetGUIThreadInfo(int thread,ref Gui info);
[StructLayout(LayoutKind.Sequential)] struct Gui {
    public int size,flags;
    public IntPtr active,focus,capture,menu,move,caret;
    public int l,t,r,b;
}
public static IntPtr Focus(IntPtr h) {
    Gui g=new Gui();g.size=Marshal.SizeOf<Gui>();
    if(!GetGUIThreadInfo(GetWindowThreadProcessId(h,IntPtr.Zero),ref g))throw new Exception("GUIThreadInfo");
    return g.focus;
}
}
"@
function Invoke-CommandId([int]$id){$null=[OptionTest]::SendMessage($main,273,$id,0)}
function Get-Field([int]$id){[OptionTest]::GetDlgItem($panel,$id)}
function Set-Field([int]$id,[string]$value){
    if(![OptionTest]::Set((Get-Field $id),12,0,$value)){throw "Cannot set $id"}
}
function Get-Name([IntPtr]$h){[Windows.Automation.AutomationElement]::FromHandle($h).Current.Name}
function Assert-Clear {
    if((Get-Name $view).Contains('입력 오류')){throw 'Stale input error'}
}
function Send-Escape {
    $target=[OptionTest]::Focus($main)
    if(!$target -or ![OptionTest]::PostMessage($target,256,27,1)){throw 'Cannot post Escape'}
    $until=[datetime]::UtcNow.AddSeconds(3)
    while([OptionTest]::Focus($main) -ne $view){
        if([datetime]::UtcNow -gt $until){throw 'Escape did not restore canvas focus'}
        Start-Sleep -Milliseconds 10
    }
    Assert-Clear
}
function Assert-Field([int]$id,[string]$expected){
    $focus=[OptionTest]::Focus($main)
    $field=Get-Field $id
    $name=Get-Name $view
    $sel=[OptionTest]::SendMessage($field,176,0,0).ToInt64()
    $length=[OptionTest]::SendMessage($field,14,0,0).ToInt32()
    $ok=$field -eq $focus -and $sel -eq ($length -shl 16) -and $name.Contains($expected)
    if(!$ok -and !$Probe){throw "Field $id focused=$($focus -eq $field) selection=$sel length=$length canvas=$name"}
    "Field $id $(Get-Name $field) focused=$($focus -eq $field) selection=$sel canvas=$name"
}
$src=Join-Path $env:TEMP ("option-"+[guid]::NewGuid()+".fw3edit")
try{
    $null=& "$Package/fw3imgedit.exe" new 320 240 FF337755 $src
    if($LASTEXITCODE){throw 'Fixture failed'}
    $process=Start-Process "$Package/FW3ImageEdit.exe" -WindowStyle Hidden -ArgumentList ('"'+$src+'"') -PassThru
    Start-Sleep -Milliseconds 1200
    $main=[IntPtr](& $ctl attach $process.Id info|ConvertFrom-Json).hwnd
    $view=[OptionTest]::FindWindowEx($main,0,'FW3ImageEdit.Canvas',0)
    $panel=[OptionTest]::FindWindowEx($main,0,'Static',0)
    Invoke-CommandId 828
    Assert-Field 1010 ''
    Set-Field 1011 '101'
    Invoke-CommandId 1120
    Assert-Field 1011 '0~100'
    if($Measure){
        $element=[Windows.Automation.AutomationElement]::FromHandle($view)
        $field=Get-Field 1011
        $samples=foreach($i in 0..100){
            Set-Field 1011 "$($i+101)"
            $timer=[Diagnostics.Stopwatch]::StartNew()
            Invoke-CommandId 1120
            $name=$element.Current.Name
            $elapsed=$timer.Elapsed.TotalMilliseconds
            if(!$Probe -and (!$name.Contains('불투명도 · 0~100') -or [OptionTest]::Focus($main) -ne $field)){
                throw "Missing error at attempt $i"
            }
            if($i){$elapsed}
        }
        $sorted=@($samples|Sort-Object)
        "Apply to UIA read ms median $(($sorted[49]+$sorted[50])/2) p95 $($sorted[94]) max $($sorted[-1])"
    }
    Set-Field 1011 '42'
    Assert-Clear
    Set-Field 1010 ''
    Invoke-CommandId 1120
    Start-Sleep -Milliseconds 150
    Assert-Field 1010 '레이어 이름'
    Invoke-CommandId 1121
    Invoke-CommandId 857
    Set-Field 1090 '12abc'
    Invoke-CommandId 1120
    Start-Sleep -Milliseconds 150
    Assert-Field 1090 '-100~100'
    if(!$Probe){
        Set-Field 1090 '0'
        Set-Field 1094 '130'
        Set-Field 1095 '130'
        Invoke-CommandId 1120
        Assert-Field 1095 '검정점보다 큰 값'
        Send-Escape
        Invoke-CommandId 306
        Assert-Field 1001 ''
        Invoke-CommandId 1030
        Set-Field 1001 '16384'
        Set-Field 1002 '16384'
        Invoke-CommandId 1120
        Assert-Field 1002 '4096픽셀'
        Set-Field 1001 '12345678901234567890123456789012'
        Invoke-CommandId 1120
        Assert-Field 1001 '1~16384'
        Send-Escape
        Invoke-CommandId 893
        Set-Field 1138 '180.1'
        Invoke-CommandId 1120
        Assert-Field 1138 '-180~180'
        Send-Escape
        Invoke-CommandId 828
        Set-Field 1011 '123'
        Invoke-CommandId 1120
        Assert-Field 1011 '불투명도'
        foreach($digit in '100'.ToCharArray()){
            $null=[OptionTest]::SendMessage((Get-Field 1011),258,[int]$digit,1)
        }
        Assert-Clear
        Invoke-CommandId 1120
        if([OptionTest]::Focus($main) -ne $view){throw 'Apply did not restore canvas focus'}
        foreach($id in 1010,1011){
            if([OptionTest]::GetWindowLong((Get-Field $id),-16) -band 0x10000000){
                throw "Layer field $id still visible after apply"
            }
        }
        if(!(Get-Name $view).Contains(', 불투명도 100%, 일반')){throw 'Missing committed layer properties'}
        Assert-Clear
    }
    $state=& $ctl attach $process.Id canvas info|ConvertFrom-Json
    "Revision $($state.revision)"
    if(!$Probe -and ($state.revision -ne 0 -or $state.width -ne 320 -or $state.height -ne 240)){
        throw 'Invalid input changed the document'
    }
}finally{
    if($process){
        if($main){$null=[OptionTest]::PostMessage($main,16,0,0)}
        if(!$process.WaitForExit(1200)){$process.Kill();$process.WaitForExit()}
        $process.Dispose()
    }
    if(Test-Path -LiteralPath $src){Remove-Item -LiteralPath $src}
}

