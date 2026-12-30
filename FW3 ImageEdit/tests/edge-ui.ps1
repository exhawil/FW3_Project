param([string]$Package="$PSScriptRoot/../build/Release",[switch]$RasterObject,[switch]$Toolbar,[string]$AccessTest,[int]$MeasurePick=0,[switch]$CheckHistory)
if($CheckHistory -and $MeasurePick -lt 21){throw "CheckHistory requires at least 21 picks"}
$ErrorActionPreference='Stop'
$dir=New-Item -ItemType Directory -Path "$PSScriptRoot/../build/edge-$([guid]::NewGuid().ToString('N'))"
$ctl=(Resolve-Path "$PSScriptRoot/../../FW3 CLI_Set/build/release/Release/fw3-control.exe").Path
$bin=(Resolve-Path $Package).Path
Add-Type -AssemblyName UIAutomationClient,UIAutomationTypes
Add-Type @'
using System;
using System.Runtime.InteropServices;
public static class EdgeProbe {
    [DllImport("oleacc.dll")] static extern int AccessibleObjectFromWindow(IntPtr hwnd,uint id,ref Guid iid,[MarshalAs(UnmanagedType.Interface)] out object obj);
    public static object Accessible(IntPtr hwnd){
        var iid=new Guid("618736E0-3C3D-11CF-810C-00AA00389B71");
        object obj;
        Marshal.ThrowExceptionForHR(AccessibleObjectFromWindow(hwnd,0xFFFFFFFC,ref iid,out obj));
        return obj;
    }
    [DllImport("user32.dll",CharSet=CharSet.Unicode)]public static extern IntPtr FindWindowEx(IntPtr h,IntPtr a,string c,IntPtr t);
    [DllImport("user32.dll",CharSet=CharSet.Unicode,EntryPoint="SendMessageW")]public static extern IntPtr Set(IntPtr h,int m,int w,string text);
    [DllImport("user32.dll")]public static extern IntPtr SendMessage(IntPtr h,int m,int w,int l);
    [DllImport("user32.dll")]public static extern bool PostMessage(IntPtr h,int m,int w,int l);
    [StructLayout(LayoutKind.Sequential)]public struct R {public int x,y,w,h;}
    [DllImport("user32.dll")]public static extern IntPtr GetDlgItem(IntPtr h,int id);
    [DllImport("user32.dll")]public static extern IntPtr GetWindow(IntPtr h,int cmd);
    [DllImport("user32.dll")]public static extern int GetWindowLongW(IntPtr h,int index);
    [DllImport("user32.dll")]public static extern bool GetWindowRect(IntPtr h,out R r);
    [DllImport("user32.dll")]public static extern bool SetWindowPos(IntPtr h,IntPtr after,int x,int y,int w,int height,int flags);
    [DllImport("user32.dll")]public static extern uint GetGuiResources(IntPtr process,uint flag);
    [DllImport("user32.dll")]public static extern uint GetDpiForWindow(IntPtr h);
    [DllImport("user32.dll")]public static extern bool GetClientRect(IntPtr h,out R r);
}
'@
function Invoke-Tool([int]$id){$null=[EdgeProbe]::SendMessage($main,273,$id,0)}
function Send-Pointer([int]$msg,[int]$x,[int]$y){
    $r=New-Object EdgeProbe+R
    if(![EdgeProbe]::GetClientRect($view,[ref]$r)){throw 'No canvas'}
    $pt=([int][math]::Floor(($r.w-160)/2)+$x)+65536*([int][math]::Floor(($r.h-160)/2)+$y)
    $null=[EdgeProbe]::SendMessage($view,$msg,[int]($msg -ne 514),$pt)
}
function Invoke-Drag($x,$y,$u,$v){
    Send-Pointer 513 $x $y
    Send-Pointer 512 $u $v
    Send-Pointer 514 $u $v
}
function Assert-Name($pattern){
    $limit=[datetime]::UtcNow.AddSeconds(4)
    do{$label=$element.Current.Name;if($label -match $pattern){return};Start-Sleep -Milliseconds 30}while([datetime]::UtcNow -lt $limit)
    throw "Expected $pattern got $label"
}
function Get-Frame($name){
    $limit=[datetime]::UtcNow.AddSeconds(8)
    do{
        $null=& $ctl attach $proc.Id canvas snapshot "$dir/$name.png" 2>$null
        if(!$LASTEXITCODE){return (Get-FileHash "$dir/$name.png").Hash}
        Start-Sleep -Milliseconds 50
    }while([datetime]::UtcNow -lt $limit)
    throw 'Missing frame'
}
try{
    $path="$dir/edge.fw3edit"
    $ops=if($RasterObject){
        @('layer-add:Lower','select-rect:replace:50,50,30,30','fill:FF00AA00','select-clear',
          'select-rect:replace:6,120,20,18','fill:FF00AA00','select-clear',
          'layer-add:Upper','select-rect:replace:30,30,80,80','fill:FFFF0033',
          'select-rect:replace:40,40,60,60','clear-pixels','select-clear')
    }else{@('select-rect:replace:40,40,60,60','fill:FFFF0033')}
    if($MeasurePick){
        $null=& "$bin/fw3imgedit.exe" new 4320 7680 00000000 $path 'layer-add:Islands' 'select-rect:replace:0,0,1,1' 'fill:FF112233' 'select-rect:replace:4319,7679,1,1' 'fill:FF112233' 'select-rect:replace:2090,3810,50,60' 'fill:FF112233' 'select-rect:replace:2115,3835,25,35' 'clear-pixels' 'select-rect:replace:2180,3810,40,60' 'fill:FF223344' 'select-rect:replace:2200,3840,20,30' 'clear-pixels' 'select-clear'
    }else{$null=& "$bin/fw3imgedit.exe" new 160 160 FFFFFFFF $path @ops}
    if($LASTEXITCODE){throw 'Fixture failed'}
    $proc=Start-Process "$bin/FW3ImageEdit.exe" -WindowStyle Hidden -ArgumentList ('"'+$path+'"') -PassThru
    Start-Sleep -Milliseconds 1300
    $main=[IntPtr](& $ctl attach $proc.Id info|ConvertFrom-Json).hwnd
    $view=[EdgeProbe]::FindWindowEx($main,0,'FW3ImageEdit.Canvas',0)
    $element=[Windows.Automation.AutomationElement]::FromHandle($view)
    if($MeasurePick){
        Assert-Name '4320 × 7680'
        Invoke-Tool 309
        $timer=[Diagnostics.Stopwatch]::StartNew()
        Invoke-Tool 234
        $activation=$timer.Elapsed.TotalMilliseconds
        if($element.Current.Name -match '선택 [0-9]+ ×'){throw 'Unexpected multi-selection'}
        $null=[EdgeProbe]::SendMessage($view,15,0,0)
        $times=@()
        $proc.Refresh()
        $mem=$proc.PrivateMemorySize64
        $cpu=$proc.TotalProcessorTime
        $handles=$proc.HandleCount
        $gdi=[EdgeProbe]::GetGuiResources($proc.Handle,0)
        $samples=@()
        for($i=0;$i -lt $MeasurePick;$i++){
            $x=if($i%2){110}else{20}
            $expected=if($i%2){40}else{50}
            $timer.Restart()
            Invoke-Drag $x 62 $x 62
            $null=[EdgeProbe]::SendMessage($view,15,0,0)
            $times+=$timer.Elapsed.TotalMilliseconds
            Assert-Name "선택 $expected × 60"
            if($MeasurePick -gt 100 -and (($i+1)%100 -eq 0)){
                $proc.Refresh()
                $samples+=[pscustomobject]@{
                    After=$i+1
                    Handles=$proc.HandleCount
                    Gdi=[EdgeProbe]::GetGuiResources($proc.Handle,0)
                    PrivateMiB=$proc.PrivateMemorySize64/1MB
                }
            }
        }
        $proc.Refresh()
        $sorted=@($times|Sort-Object)
        [pscustomobject]@{
            Count=$MeasurePick
            OpenMs=$activation
            MedianMs=(($sorted[[int][math]::Floor(($MeasurePick-1)/2)]+$sorted[[int][math]::Floor($MeasurePick/2)])/2)
            P95Ms=$sorted[[int][math]::Ceiling(.95*$MeasurePick)-1]
            MaxMs=$sorted[-1]
            CpuMs=($proc.TotalProcessorTime-$cpu).TotalMilliseconds
            PrivateDeltaMiB=($proc.PrivateMemorySize64-$mem)/1MB
            PeakWorkingMiB=$proc.PeakWorkingSet64/1MB
            HandleDelta=$proc.HandleCount-$handles
            GdiDelta=[EdgeProbe]::GetGuiResources($proc.Handle,0)-$gdi
            Samples=$samples
        }|ConvertTo-Json -Compress -Depth 4
        if($CheckHistory){
            $index=$MeasurePick-1
            foreach($command in 205,206){
                for($step=0;$step -lt 20;$step++){
                    Invoke-Tool $command
                    if($command -eq 205){$index--}else{$index++}
                    if($index%2){Assert-Name '선택 40 × 60, 선택 위치 X 2180, Y 3810'}
                    else{Assert-Name '선택 50 × 60, 선택 위치 X 2090, Y 3810'}
                }
            }
        }
        return
    }
    if($Toolbar){
        function Bounds($hw){
            $r=New-Object EdgeProbe+R
            if(![EdgeProbe]::GetWindowRect($hw,[ref]$r)){throw 'Missing window'}
            return $r
        }
        function Visible($hw){return ([EdgeProbe]::GetWindowLongW($hw,-16) -band 0x10000000) -ne 0}
        $scale=[EdgeProbe]::GetDpiForWindow($main)/96
        Invoke-Tool 207
        $pane=[IntPtr]::Zero
        $tab=[EdgeProbe]::GetDlgItem($main,1380)
        for($w= [EdgeProbe]::GetWindow($main,5); $w -ne 0; $w=[EdgeProbe]::GetWindow($w,2)){
            if([EdgeProbe]::GetDlgItem($w,1183) -ne 0){$pane=$w;break}
        }
        if(!$pane -or !(Visible $pane)){throw 'Missing options toolbar'}
        foreach($width in 1760,780,1760){
            $null=[EdgeProbe]::SetWindowPos($main,0,0,0,[int]($width*$scale),[int](800*$scale),22)
            Start-Sleep -Milliseconds 250
            $area=Bounds $pane
            $height=$area.h-$area.y
            if($area.y -lt (Bounds ([EdgeProbe]::GetDlgItem($main,207))).h -or $area.h -ne (Bounds $tab).y -or (Bounds $view).y -lt $area.h){throw 'Toolbar not between main toolbar and tabs'}
            $boxes=@()
            for($w=[EdgeProbe]::GetWindow($pane,5);$w -ne 0;$w=[EdgeProbe]::GetWindow($w,2)){
                if(!(Visible $w)){continue}
                $box=Bounds $w
                if($box.x -lt $area.x -or $box.w -gt $area.w -or $box.y -lt $area.y -or $box.h -gt $area.h){throw 'Clipped option'}
                foreach($a in $boxes){
                    if($box.x -lt $a.w -and $box.w -gt $a.x -and $box.y -lt $a.h -and $box.h -gt $a.y){throw 'Overlapping options'}
                }
                $boxes+=$box
            }
            "Width $width DIP, toolbar height $height px, $($boxes.Count) controls"
            if($boxes.Count -lt 12 -or (($height -gt 40*$scale) -ne ($width -eq 780))){throw 'Toolbar wrap mismatch'}
        }
        Invoke-Tool 309
        foreach($pair in @(@(1183,31),@(1204,20),@(1197,76),@(1198,91))){
            if(![EdgeProbe]::Set([EdgeProbe]::GetDlgItem($pane,$pair[0]),12,0,[string]$pair[1])){throw 'Cannot set brush option'}
        }
        foreach($field in @(@(1183,'크기','31'),@(1204,'시작 굵기','20'),@(1197,'속도 감도','76'),@(1198,'끝 가늘게','91'))){
            $control=[EdgeProbe]::Accessible([EdgeProbe]::GetDlgItem($pane,$field[0]))
            if($AccessTest){
                & $AccessTest ([EdgeProbe]::GetDlgItem($pane,$field[0])).ToInt64() $field[1] $field[2]
                if($LASTEXITCODE){throw "UI Automation failed for $($field[1])"}
            }
            $name=$control.accName(0)
            $value=$control.accValue(0)
            $role=$control.accRole(0)
            $state=$control.accState(0)
            "Brush field $($field[0]) name=$name value=$value role=$role state=$state"
            if(!$name.Contains($field[1]) -or $value -ne $field[2] -or $role -ne 42 -or ($state -band 65)){throw 'Inaccessible brush option'}
        }
        $null=[EdgeProbe]::SendMessage($pane,273,1183+768*65536,0)
        Invoke-Drag 25 25 135 25
        $null=Get-Frame thin
        Assert-Name '브러시 원형 31 픽셀'
        if((& "$bin/fw3imgedit.exe" sample "$dir/thin.png" 25 33|ConvertFrom-Json).argb -ne 'FFFFFFFF'){throw 'Heavy initial dab'}
        Invoke-Tool 205
        $null=[EdgeProbe]::Set([EdgeProbe]::GetDlgItem($pane,1204),12,0,'100')
        Invoke-Drag 25 25 135 25
        $null=Get-Frame thick
        if((& "$bin/fw3imgedit.exe" sample "$dir/thick.png" 25 33|ConvertFrom-Json).argb -eq 'FFFFFFFF'){throw 'Full initial width missing'}
        Invoke-Tool 205
        'Brush start width 20% and 100% matched with speed sensitivity and end taper'
        Invoke-Tool 239
        if((Visible $pane) -or (Bounds $tab).y -ne $area.y){throw 'Collapse failed'}
        Invoke-Tool 239
        Invoke-Tool 230
        if(!(Visible $pane) -or !(Visible ([EdgeProbe]::GetDlgItem($pane,231))) -or (Visible ([EdgeProbe]::GetDlgItem($pane,1183)))){throw 'Tool change failed'}
        Invoke-Tool 306
        if(!(Visible ([EdgeProbe]::GetDlgItem($pane,1001)))){throw 'Resize options missing'}
        Invoke-Tool 1121
        return
    }
    Invoke-Tool 309
    Invoke-Tool 610
    if($RasterObject){
        function Assert-Pixel($frame,$x,$y,$expected){
            $value=(& "$bin/fw3imgedit.exe" sample "$dir/$frame.png" $x $y|ConvertFrom-Json).argb
            if($value -ne $expected){throw "$frame ($x,$y) expected $expected got $value"}
        }
        Invoke-Tool 234
        Assert-Name '레이어 3 Upper.*선택 80 × 80'
        Invoke-Tool 304
        $null=Get-Frame inverted
        Assert-Pixel inverted 35 36 FF00FFCC
        Assert-Pixel inverted 60 60 FF00AA00
        Invoke-Drag 60 60 72 69
        Assert-Name '레이어 2 Lower.*선택 30 × 30, 선택 위치 X 62, Y 59'
        $null=Get-Frame moved
        Assert-Pixel moved 51 51 FFFFFFFF
        Assert-Pixel moved 90 85 FF00AA00
        Assert-Pixel moved 7 121 FF00AA00
        Invoke-Drag 92 89 112 109
        Assert-Name '선택 50 × 50'
        $null=Get-Frame resized
        Assert-Pixel resized 97 96 FF00AA00
        Assert-Pixel resized 7 121 FF00AA00
        Invoke-Drag 15 129 15 129
        Assert-Name '레이어 2 Lower.*선택 20 × 18, 선택 위치 X 6, Y 120'
        Invoke-Tool 304
        $null=Get-Frame separate
        Assert-Pixel separate 7 121 FFFF55FF
        Assert-Pixel separate 97 96 FF00AA00
        Invoke-Tool 205
        $null=Get-Frame noEffect
        Invoke-Tool 205
        Assert-Name '레이어 2 Lower.*선택 50 × 50'
        Invoke-Tool 205
        if((Get-Frame restored) -ne (Get-FileHash "$dir/moved.png").Hash){throw 'Resize undo failed'}
        Invoke-Tool 316
        if($element.Current.Name -match '선택 [0-9]+ ×'){throw 'Raster selection still active'}
        Invoke-Tool 234
        if($element.Current.Name -match '선택 [0-9]+ ×'){throw 'Multiple islands selected automatically'}
        Invoke-Tool 205
        Assert-Name '레이어 2 Lower.*선택 30 × 30, 선택 위치 X 62, Y 59'
        Invoke-Tool 205
        $null=Get-Frame unmoved
        Invoke-Tool 205
        Assert-Name '레이어 3 Upper.*선택 80 × 80'
        Invoke-Tool 205
        $null=Get-Frame original
        Assert-Pixel original 35 36 FFFF0033
        Invoke-Tool 207
        if($element.Current.Name -match '선택 [0-9]+ ×'){throw 'Brush clipped by raster selection'}
        'Raster auto-selection, effect, transparent hit, drag, resize, undo and deselect matched'
        return
    }
    Invoke-Tool 209
    Invoke-Drag -12 -14 39 44
    Assert-Name '선택 40 × 45'
    Invoke-Tool 316
    Invoke-Drag 180 170 120 115
    Assert-Name '선택 40 × 45'
    Invoke-Tool 316
    Invoke-Tool 218
    Invoke-Drag -20 -20 59 59
    Assert-Name '선택 60 × 60'
    Invoke-Tool 316
    Invoke-Tool 219
    Send-Pointer 513 -10 -12
    Send-Pointer 512 50 -12
    Send-Pointer 512 50 50
    Send-Pointer 514 -10 50
    Assert-Name '선택 50 × 50'
    Invoke-Tool 316
    Invoke-Tool 243
    foreach($p in @(@(-10,-12),@(50,-12),@(50,50),@(-10,50),@(-10,-12))){
        Send-Pointer 513 $p[0] $p[1]
        Send-Pointer 514 $p[0] $p[1]
    }
    Assert-Name '선택 50 × 50'
    Invoke-Tool 316
    Invoke-Tool 209
    Invoke-Tool 830
    Invoke-Drag 40 40 99 99
    Assert-Name '선택 60 × 60'
    $original=Get-Frame 'original'
    Invoke-Drag 70 70 -10 70
    $moved=Get-Frame 'moved'
    if($moved -eq $original){throw 'Move did not change pixels'}
    Invoke-Drag -10 70 70 70
    if((Get-Frame 'returned') -ne $original){throw "Outside grab failed $($element.Current.Name)"}
    Invoke-Tool 205
    if((Get-Frame 'undo') -ne $moved){throw 'Undo mismatch'}
    Invoke-Tool 206
    if((Get-Frame 'redo') -ne $original){throw 'Redo mismatch'}
    Invoke-Tool 205
    Invoke-Tool 205
    'Outside selection, object return and history matched'
}finally{
    if($main){$null=[EdgeProbe]::PostMessage($main,16,0,0)}
    if($proc -and !$proc.WaitForExit(3000)){$proc.Kill();$proc.WaitForExit()}
    Remove-Item -LiteralPath $dir.FullName -Recurse -Force
}
