# Build the test-only Release GUI with /DFW3_EDIT_MEASURE. See EDITOR_PLAN.md.
$ErrorActionPreference='Stop'
$dir=New-Item -ItemType Directory -Path (Join-Path "$PSScriptRoot/../build" ("retouch-"+[guid]::NewGuid().ToString('N')))
$ctl=(Resolve-Path "$PSScriptRoot/../../FW3 CLI_Set/build/release/Release/fw3-control.exe").Path
$cli=(Resolve-Path "$PSScriptRoot/../build/Release/fw3imgedit.exe").Path
$gui=(Resolve-Path "$PSScriptRoot/../build/measure/Release/FW3ImageEdit.exe").Path
Add-Type @'
using System;
using System.Runtime.InteropServices;
public static class EditOptionsTest {
[DllImport("user32.dll",CharSet=CharSet.Unicode)]public static extern IntPtr GetProp(IntPtr h,string name);
[DllImport("user32.dll",CharSet=CharSet.Unicode)]public static extern bool SetProp(IntPtr h,string name,IntPtr value);
[DllImport("user32.dll",CharSet=CharSet.Unicode)]public static extern IntPtr SendMessage(IntPtr h,int m,int w,string text);

[DllImport("user32.dll",CharSet=CharSet.Unicode)]public static extern IntPtr FindWindowEx(IntPtr p,IntPtr a,string cls,IntPtr t);
[DllImport("user32.dll")]public static extern IntPtr GetDlgItem(IntPtr p,int id);
[DllImport("user32.dll")]public static extern IntPtr SendMessage(IntPtr h,int m,int w,int l);
[DllImport("user32.dll")]public static extern bool PostMessage(IntPtr h,int m,int w,int l);
[StructLayout(LayoutKind.Sequential)]public struct R {public int x,y,w,h;}
[DllImport("user32.dll")]public static extern bool GetClientRect(IntPtr h,out R r);
}
'@

function Invoke-EditCommand([int]$code){
    $null=[EditOptionsTest]::SendMessage($hwnd,273,$code,0)
    Start-Sleep -Milliseconds 140
}
function Read-Probe([string]$name){[long][EditOptionsTest]::GetProp($hwnd,"FW3.Measure.$name")}
function Set-Field([int]$code,[string]$value){
    $edit=[EditOptionsTest]::GetDlgItem($panel,$code)
    if(!$edit){throw "Field missing $code"}
    $null=[EditOptionsTest]::SendMessage($edit,12,0,$value)
    $null=[EditOptionsTest]::SendMessage($hwnd,273,(0x3000000+$code),0)
}
$src=Join-Path $dir 'source.fw3edit'
$null=& $cli new 4320 7680 FF153660 $src layer-add:Color fill:805B7744 select-rect:replace:2156,3836,9,9 clear-pixels fill:802A2020 select-ellipse:replace:2000,3680,320,320 select-save:Local mask-set mask-feather:12
if($LASTEXITCODE){throw 'Fixture failed'}
$beforeColor=(& $cli sample $src 2160 3840|ConvertFrom-Json).argb
$proc=Start-Process $gui -WindowStyle Hidden -ArgumentList ('"'+$src+'"') -PassThru
try{
    $deadline=[datetime]::Now.AddSeconds(15)
    do {
        Start-Sleep -Milliseconds 200
        $info=& $ctl attach $proc.Id canvas info 2>$null |ConvertFrom-Json
    }until(($info.width -eq 4320 -and !$info.busy) -or [datetime]::Now -gt $deadline)
    if($info.width -ne 4320){throw 'Test editor failed to open fixture'}
    $hwnd=[IntPtr](& $ctl attach $proc.Id info|ConvertFrom-Json).hwnd
    $view=[EditOptionsTest]::FindWindowEx($hwnd,0,'FW3ImageEdit.Canvas',0)
    $panel=[EditOptionsTest]::FindWindowEx($view,0,'Static',0)
    Invoke-EditCommand 1400
    Invoke-EditCommand 895
    $samples=@{0=@();1=@()}
    $colors=@{}
    foreach($i in 0..7){
        foreach($full in ($i%2),(1-$i%2)){
            $null=[EditOptionsTest]::SetProp($hwnd,'FW3.Measure.Full',[IntPtr]$full)
            $before=Read-Probe Ready
            $sw=[Diagnostics.Stopwatch]::StartNew()
            $ev=if($full -eq ($i%2)){'1.0'}else{'-1.0'}
            Set-Field 1145 $ev
            while((Read-Probe Ready) -eq $before){
                if($sw.ElapsedMilliseconds -gt 5000){throw 'Preview timeout'}
                [Threading.Thread]::Sleep(1)
            }
            $sw.Stop()
            $width=Read-Probe Width
            if($width -ne @(320,4320)[$full]){throw "Unexpected preview width $width"}
            $color=Read-Probe Center
            if(!$color -or ($colors.ContainsKey($ev) -and $colors[$ev] -ne $color)){throw 'Preview mismatch'}
            $colors[$ev]=$color
            if($i){$samples[$full]+=$sw.Elapsed.TotalMilliseconds}
        }
    }
    if($colors['1.0'] -eq $colors['-1.0']){throw 'No exposure change'}
    "Full ms $([math]::Round(($samples[1]|Sort-Object)[3],2)) Local ms $([math]::Round(($samples[0]|Sort-Object)[3],2))"
    $null=[EditOptionsTest]::SetProp($hwnd,'FW3.Measure.Full',[IntPtr]0)
    foreach($value in '2.0','-2.0','0.5','-1.0','1.0'){
        Set-Field 1145 $value
        [Threading.Thread]::Sleep(7)
    }
    Start-Sleep -Milliseconds 300
    if((Read-Probe Center) -ne $colors['1.0']){throw 'Stale exposure preview'}
    Invoke-EditCommand 1121
    Invoke-EditCommand 309
    Invoke-EditCommand 245
    Set-Field 1183 '21'
    Set-Field 1165 '100'
    $toggle=[EditOptionsTest]::GetDlgItem($panel,1203)
    $null=[EditOptionsTest]::SendMessage($toggle,245,0,0)
    if([EditOptionsTest]::SendMessage($toggle,240,0,0) -ne 1){throw 'Healing toggle failed'}
    $r=New-Object EditOptionsTest+R
    $null=[EditOptionsTest]::GetClientRect($view,[ref]$r)
    $pt=[int]([math]::Ceiling($r.w/2))+65536*[int]([math]::Ceiling($r.h/2))
    $times=@()
    foreach($scale in 1,1.25){
        if($scale -gt 1){Invoke-EditCommand 215}
        Invoke-EditCommand 246
        $from=$pt-[int](80*$scale)
        $null=[EditOptionsTest]::SendMessage($view,513,1,$from)
        $null=[EditOptionsTest]::SendMessage($view,514,0,$from)
        $null=[EditOptionsTest]::SendMessage($view,513,1,$pt)
        foreach($i in 1..32){
            $sw=[Diagnostics.Stopwatch]::StartNew()
            $null=[EditOptionsTest]::SendMessage($view,512,1,($pt+[int]($scale*$i)))
            $sw.Stop()
            $times+=$sw.Elapsed.TotalMilliseconds
        }
        $null=[EditOptionsTest]::SendMessage($view,514,0,($pt+[int]($scale*32)))
        $snap=Join-Path $dir 'after.png'
        $null=& $ctl attach $proc.Id canvas snapshot $snap
        $center=(& $cli sample $snap 2160 3840|ConvertFrom-Json).argb
        Remove-Item -LiteralPath $snap
        "Zoom $scale center $center"
        if(!$center -or $center -eq $beforeColor){throw 'Brush did not repair center'}
        if($scale -gt 1 -and $center -ne $prior){throw 'Repair changed with zoom'}
        $prior=$center
        $null=& $ctl attach $proc.Id undo
    }
    "Mouse move median ms $([math]::Round(($times|Sort-Object)[32],3)) peak MiB $([math]::Round($proc.PeakWorkingSet64/1MB,1))"

} finally {
    if(!$proc.HasExited -and $hwnd){
        $null=[EditOptionsTest]::PostMessage($hwnd,16,0,0)
        $null=$proc.WaitForExit(1500)
    }
    if(!$proc.HasExited){$proc.Kill();$proc.WaitForExit()}
    Remove-Item -LiteralPath $src
    Remove-Item -LiteralPath $dir
}
