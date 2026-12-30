param([string]$Baseline="$PSScriptRoot/../build/pre-layer54/FW3ImageEdit.exe",
      [string]$Candidate="$PSScriptRoot/../build/Release/FW3ImageEdit.exe",[int]$Runs=100,[switch]$Reverse,
      [switch]$Full,[switch]$PaintFrame,[switch]$ZeroOpacity,[switch]$Probe,[switch]$Jump,[switch]$Lock,[switch]$Rename,[switch]$Opacity,[switch]$WaitPreview,
      [switch]$WaitBoth,[switch]$Interleave,[switch]$Precise,[switch]$Stages,[switch]$Burst,[switch]$Gradient,[switch]$AlphaGradient,[switch]$PrimeCanvas,[switch]$CheckRelease,[switch]$Resources,[switch]$ApplyLoop,[switch]$UndoLoop,[switch]$EditAfterHide,[ValidateRange(0,10000)][int]$IdleMs=0,[switch]$CheckOpacity,
      [ValidateSet('Feather','Large','Empty','Disabled','Partial','Edges','NoMask')][string]$Mask='Feather')
$ErrorActionPreference='Stop'
$ctl=(Resolve-Path "$PSScriptRoot/../../FW3 CLI_Set/build/release/Release/fw3-control.exe").Path
$cli=(Resolve-Path "$PSScriptRoot/../build/Release/fw3imgedit.exe").Path
Add-Type @'
using System;
using System.Runtime.InteropServices;
public static class LayerTest {
public static bool PaintFrame;
[DllImport("user32.dll")]public static extern uint GetGuiResources(IntPtr process,uint flag);
[DllImport("user32.dll",CharSet=CharSet.Unicode)]public static extern IntPtr GetProp(IntPtr h,string key);
public static bool Lock;
public static bool Probe;
public static double Worst;
[StructLayout(LayoutKind.Sequential)]
struct MemoryCounters {
    public uint size,faults;
    public UIntPtr peakWorking,working,peakPaged,paged,peakNonPaged,nonPaged,pagefile,peakPagefile;
}
[DllImport("psapi.dll",SetLastError=true)]
static extern bool GetProcessMemoryInfo(IntPtr proc,out MemoryCounters counters,uint size);
public static uint PageFaults(IntPtr proc){
    MemoryCounters counters;
    if(!GetProcessMemoryInfo(proc,out counters,(uint)Marshal.SizeOf<MemoryCounters>()))
        throw new System.ComponentModel.Win32Exception(Marshal.GetLastWin32Error());
    return counters.faults;
}
[DllImport("winmm.dll")]public static extern uint timeBeginPeriod(uint ms);
[DllImport("winmm.dll")]public static extern uint timeEndPeriod(uint ms);
[DllImport("user32.dll")]public static extern IntPtr GetLastActivePopup(IntPtr h);
[DllImport("user32.dll")]public static extern IntPtr SendMessage(IntPtr h,int m,int w,int l);
[DllImport("user32.dll",CharSet=CharSet.Unicode,EntryPoint="SendMessageW")]public static extern IntPtr SendText(IntPtr h,int m,int w,string text);
[DllImport("user32.dll")]public static extern bool PostMessage(IntPtr h,int m,int w,int l);
[DllImport("user32.dll")]public static extern IntPtr GetDlgItem(IntPtr h,int id);
delegate bool Visitor(IntPtr h,IntPtr p);
[DllImport("user32.dll")]static extern bool EnumChildWindows(IntPtr h,Visitor cb,IntPtr p);
[DllImport("user32.dll")]static extern bool EnumThreadWindows(uint id,Visitor cb,IntPtr p);
[DllImport("user32.dll")]static extern uint GetWindowThreadProcessId(IntPtr h,IntPtr pid);
[DllImport("user32.dll")]static extern int GetDlgCtrlID(IntPtr h);
public static void Jump(IntPtr main,int index){
    IntPtr history=IntPtr.Zero;
    EnumThreadWindows(GetWindowThreadProcessId(main,IntPtr.Zero),(root,arg)=>{
        EnumChildWindows(root,(h,p)=>{
            if(GetDlgCtrlID(h)!=400||SendMessage(h,0x18b,0,0).ToInt32()<=index)return true;
            history=h;
            return false;
        },IntPtr.Zero);
        return history==IntPtr.Zero;
    },IntPtr.Zero);
    if(history==IntPtr.Zero||SendMessage(history,0x186,index,0).ToInt32()<0)
        throw new Exception("History selection failed at "+index+" on "+history);
    SendMessage(main,273,65536+400,0);
}
[DllImport("user32.dll",CharSet=CharSet.Unicode)]public static extern IntPtr FindWindowEx(IntPtr p,IntPtr a,string cls,IntPtr t);
[DllImport("user32.dll",CharSet=CharSet.Unicode)]static extern int GetWindowText(IntPtr p,System.Text.StringBuilder text,int n);
public static void WaitPreview(IntPtr view,int opacity){
    var watch=System.Diagnostics.Stopwatch.StartNew();
    var name=new System.Text.StringBuilder(1024);
    string expected=", 미리보기 불투명도 "+opacity+"%, 일반";
    while(watch.ElapsedMilliseconds<10000){
        if(GetWindowText(view,name,1024)>0 && name.ToString().Contains(expected))return;
        System.Threading.Thread.Sleep(1);
    }
    throw new Exception("Expected "+expected+" got "+name);
}
public static void WaitCommit(IntPtr view,int index,int opacity){
    var watch=System.Diagnostics.Stopwatch.StartNew();
    var name=new System.Text.StringBuilder(1024);
    string expected=", 레이어 2 Test"+index+",";
    if(opacity>=0) expected+=" 불투명도 "+opacity+"%, 일반";
    while(watch.ElapsedMilliseconds<10000){
        if(GetWindowText(view,name,1024)>0 && name.ToString().Contains(expected)
           && !name.ToString().Contains("미리보기 불투명도"))return;
        System.Threading.Thread.Sleep(1);
    }
    throw new Exception("Expected "+expected+" got "+name);
}
[DllImport("user32.dll")]static extern bool IsWindowEnabled(IntPtr h);
public static IntPtr LayerList;
public static void FindLayerList(IntPtr main){
    LayerList=IntPtr.Zero;
    EnumChildWindows(main,(h,p)=>{
        if(GetDlgCtrlID(h)!=401)return true;
        LayerList=h;
        return false;
    },IntPtr.Zero);
    if(LayerList==IntPtr.Zero)throw new Exception("Missing layer list");
}
public static double Toggle(IntPtr main,IntPtr view,int id,bool hidden){
    var name=new System.Text.StringBuilder(1024);
    var watch=System.Diagnostics.Stopwatch.StartNew();
    Worst=0;
    SendMessage(main,273,Lock&&id==402?867:id,0);
    do {
        if(Probe){
            long before=System.Diagnostics.Stopwatch.GetTimestamp();
            SendMessage(main,0,0,0);
            Worst=Math.Max(Worst,(System.Diagnostics.Stopwatch.GetTimestamp()-before)*1000.0/System.Diagnostics.Stopwatch.Frequency);
        }
        if((LayerList==IntPtr.Zero||IsWindowEnabled(LayerList))&&GetWindowText(view,name,1024)>0 && name.ToString().Contains(Lock?", 잠김":", 숨김")==hidden){
            if(PaintFrame)SendMessage(view,15,0,0);
            return watch.Elapsed.TotalMilliseconds;
        }
        System.Threading.Thread.Sleep(1);
    } while(watch.ElapsedMilliseconds<10000);
    throw new Exception("Visibility timeout "+name);
}
}
'@
function Write-Resources([string]$stage){
    $memory=@(Get-CimInstance -ClassName Win32_PerfRawData_GPUPerformanceCounters_GPUProcessMemory -Filter "Name LIKE 'pid_$($proc.Id)_%'" |
        Where-Object {$_.Name.StartsWith("pid_$($proc.Id)_")})
    $gpu='unavailable'
    if($memory.Count){
        $gpu=(@('DedicatedUsage','SharedUsage','TotalCommitted')|ForEach-Object {
            [math]::Round(($memory|Measure-Object -Property $_ -Sum).Sum/1MB,2)
        }) -join '/'
    }
    $proc.Refresh()
    Write-Host "$build $stage GDI=$([LayerTest]::GetGuiResources($proc.Handle,0)) USER=$([LayerTest]::GetGuiResources($proc.Handle,1)) handles=$($proc.HandleCount) privateMiB=$([math]::Round($proc.PrivateMemorySize64/1MB,1)) GPUdedicated/shared/commitMiB=$gpu"
}
function Get-State { & $ctl attach $proc.Id canvas info|ConvertFrom-Json }
function Set-LayerField([int]$id,[string]$value) {
    $box=[LayerTest]::GetDlgItem($panel,$id)
    # The single-line edit sends EN_CHANGE through the options pane on WM_SETTEXT.
    if(!$box -or ![LayerTest]::SendText($box,12,0,$value)){throw "Cannot set field $id"}
}
function Assert-Layer([string]$name,[int]$revision) {
    $hash=Get-CanvasHash "$build-state-$revision-$([guid]::NewGuid().ToString('N'))"
    $state=Get-State
    if($state.revision -ne $revision -or !$element.Current.Name.Contains("레이어 2 $name,") -or
       $element.Current.Name.Contains('미리보기 불투명도')){
        throw "Unexpected revision $($state.revision) or layer $($element.Current.Name)"
    }
    return $hash
}
function Get-CanvasHash($name) {
    # Undo can publish the new layer name while the worker is still composing.
    $wait=[Diagnostics.Stopwatch]::StartNew()
    do {
        $result=& $ctl attach $proc.Id canvas snapshot "$dir/$name.png" 2>&1
        if(!$LASTEXITCODE){break}
        if("$result" -notmatch 'canvas busy' -or $wait.ElapsedMilliseconds -ge 10000){
            throw "Snapshot failed $name $result"
        }
        Start-Sleep -Milliseconds 20
    }while($true)
    (Get-FileHash "$dir/$name.png").Hash
}
if($IdleMs -and !$ApplyLoop -and ($Interleave -or $Opacity -or $Rename)){throw 'Use IdleMs with ApplyLoop or visibility tests'}
if($Resources -and !$UndoLoop){throw 'Resource sampling requires UndoLoop'}
if($CheckRelease -and ($IdleMs -ne 1000 -or !$Full -or $Mask -ne 'Disabled' -or $UndoLoop -or $EditAfterHide -or $Jump -or $ApplyLoop -or $Interleave -or $Opacity -or $Rename -or $Lock)){throw 'CheckRelease requires repeated full visibility toggles at 1000 ms with mask disabled'}
if($EditAfterHide -and ($Interleave -or $Opacity -or $Rename -or $Jump -or $UndoLoop -or $Lock)){throw 'Use EditAfterHide with visibility tests'}
if($UndoLoop -and ($Interleave -or $Rename -or $Opacity -or $Jump -or $Lock)){throw 'UndoLoop requires visibility mode'}
if($CheckOpacity -and !$ApplyLoop){throw 'CheckOpacity requires ApplyLoop'}
if($ApplyLoop -and (!$Interleave -or $Burst)){throw 'Use ApplyLoop with Interleave without Burst'}
if($Runs -lt 2 -or $Runs%2){throw 'Use an even run count'}
[LayerTest]::PaintFrame=$PaintFrame.IsPresent
[LayerTest]::Lock=$Lock.IsPresent
[LayerTest]::Probe=$Probe.IsPresent
$dir=New-Item -ItemType Directory -Path "$PSScriptRoot/../build/layer-$([guid]::NewGuid().ToString('N'))"
try {
    $paint=if($Full){'fill:80EE3366'}else{'shape:rect-fill:pixel:1:CFEE3366:1850,3500,2450,4050'}
    if($Gradient){$paint='gradient:linear:80EE3366:8023ABF2:0,0,4319,7679'}
    if($AlphaGradient){$paint='gradient:linear:10EE3366:F023ABF2:0,0,4319,7679'}
    $initialOpacity=if($ZeroOpacity){'layer-opacity:0'}else{'layer-opacity:100'}
    $ops=@('select-ellipse:replace:1950,3600,400,350','mask-from-selection:8','select-clear')
    switch($Mask){
        'Large' {$ops[0]='select-ellipse:replace:1950,3600,2350,3950'}
        'Empty' {$ops=@('mask-set','mask-invert')}
        'Disabled' {$ops+='mask-properties:100,0'}
        'Partial' {$ops+='mask-properties:55,1'}
        'Edges' {$ops=@('select-rect:replace:4301,7601,19,79','mask-set','select-clear')}
        'NoMask' {$ops=@()}
    }
    $null=& $cli new 4320 7680 FF334455 "$dir/source.fw3edit" layer-add:Mark $paint @ops $initialOpacity
    if($LASTEXITCODE){throw 'Fixture failed'}
    $order=if($Reverse){'Candidate','Baseline'}else{'Baseline','Candidate'}
    $hashes=@{}
    if($Interleave){
        # Run both versions on the same document, one request at a time in AB/BA order.
        $metrics=@('Times','Input','Ready','Paint')
        if($Stages){
            $stagesToRead=if($ApplyLoop){
                'Focus','Launch','Buttons','Tools','Place','Visibility','Workspace','Layers','Title','CommitBlend'
            }else{'Queue','Retry','Blend'}
            $metrics+=$stagesToRead
        }
        $apps=@{}
        $period=$null
        try {
            foreach($build in $order){
                $exe=if($build -eq 'Baseline'){$Baseline}else{$Candidate}
                $proc=Start-Process $exe -WindowStyle Hidden -ArgumentList ('"'+$dir+'\source.fw3edit"') -PassThru
                $app=$apps[$build]=@{Process=$proc}
                foreach($metric in $metrics){$app[$metric]=@()}
                Start-Sleep -Milliseconds 1800
                $hwnd=$app.Main=[IntPtr](& $ctl attach $proc.Id info|ConvertFrom-Json).hwnd
                if((Get-State).width -ne 4320){throw 'Missing canvas'}
                $view=$app.View=[LayerTest]::FindWindowEx($hwnd,0,'FW3ImageEdit.Canvas',0)
                $panel=$app.Panel=[LayerTest]::FindWindowEx($hwnd,0,'Static',0)
                $null=[LayerTest]::SendMessage($hwnd,273,828,0)
                if($PrimeCanvas){
                    $prime=[Diagnostics.Stopwatch]::StartNew()
                    $null=[LayerTest]::SendMessage($view,15,0,0)
                    Write-Host "$build original canvas ms $($prime.Elapsed.TotalMilliseconds)"
                }
                $faultsBefore=[LayerTest]::PageFaults($proc.Handle)
                $initial=[Diagnostics.Stopwatch]::StartNew()
                Set-LayerField 1011 '43'
                $sent=$initial.Elapsed.TotalMilliseconds
                [LayerTest]::WaitPreview($view,43)
                $ready=$initial.Elapsed.TotalMilliseconds
                $null=[LayerTest]::SendMessage($view,15,0,0)
                $app.FirstMs=$initial.Elapsed.TotalMilliseconds
                Write-Host "$build initial send $sent wait $($ready-$sent) paint $($app.FirstMs-$ready)"
                $app.FirstFaults=[LayerTest]::PageFaults($proc.Handle)-$faultsBefore
            }
            foreach($app in $apps.Values){
                $app.Cpu=$app.Process.TotalProcessorTime
                $app.Faults=[LayerTest]::PageFaults($app.Process.Handle)
            }
            # Limit the test process's Sleep(1) polling jitter. Never change the editor's timer.
            if($Burst -or $Precise){
                $period=[LayerTest]::timeBeginPeriod(1)
                if($period -ne 0){throw 'Timer unavailable'}
            }
            foreach($i in 1..$Runs){
                # Avoid comparing only the background on the final snapshot.
                $value=if($ApplyLoop -and $i -eq $Runs -and ($i*37)%100 -eq 0){43}else{($i*37)%100}
                foreach($index in 0,1){
                    $app=$apps[$order[($index+$i)%2]]
                    $hwnd=$app.Main
                    $view=$app.View
                    $panel=$app.Panel
                    if($ApplyLoop -and $i -gt 1){
                        $null=[LayerTest]::SendMessage($hwnd,273,828,0)
                    }
                    if($Burst){
                        foreach($offset in 7..1){
                            Set-LayerField 1011 "$(($value+$offset)%100)"
                            [Threading.Thread]::Sleep(3)
                        }
                    }
                    $timer=[Diagnostics.Stopwatch]::StartNew()
                    Set-LayerField 1011 "$value"
                    $sent=$timer.Elapsed.TotalMilliseconds
                    [LayerTest]::WaitPreview($view,$value)
                    $start=$timer.Elapsed.TotalMilliseconds
                    $null=[LayerTest]::SendMessage($view,15,0,0)
                    if($ApplyLoop){
                        Set-LayerField 1010 "Test$i"
                        if($IdleMs){Start-Sleep -Milliseconds $IdleMs}
                        $timer.Restart()
                        $null=[LayerTest]::SendMessage($hwnd,273,1120,0)
                        $sent=$timer.Elapsed.TotalMilliseconds
                        $check=if($CheckOpacity -and $app -eq $apps.Candidate){$value}else{-1}
                        [LayerTest]::WaitCommit($view,$i,$check)
                        $start=$timer.Elapsed.TotalMilliseconds
                        $null=[LayerTest]::SendMessage($view,15,0,0)
                    }
                    $ms=$timer.Elapsed.TotalMilliseconds
                    if($i -eq 1){$app.NextFaults=[LayerTest]::PageFaults($app.Process.Handle)-$app.Faults}
                    $app.Times+=$ms
                    $app.Input+=$sent
                    $app.Ready+=($start-$sent)
                    $app.Paint+=($ms-$start)
                    if($Stages){
                        foreach($metric in $stagesToRead){
                            $us=[long][LayerTest]::GetProp($hwnd,"FW3.Measure.$metric")
                            if(!$us){throw 'Stages requires a FW3_EDIT_MEASURE build'}
                            $app[$metric]+=($us-1)/1000.0
                        }
                    }
                }
            }
            foreach($build in $order){
                $app=$apps[$build]
                $app.Process.Refresh()
                Write-Host "$build peak working set MiB $([math]::Round($app.Process.PeakWorkingSet64/1MB,1)) private MiB $([math]::Round($app.Process.PrivateMemorySize64/1MB,1))"
                $cpu=($app.Process.TotalProcessorTime-$app.Cpu).TotalMilliseconds
                $faults=[LayerTest]::PageFaults($app.Process.Handle)-$app.Faults
                $at=[Array]::IndexOf($app.Times,($app.Times|Measure-Object -Maximum).Maximum)
                $laterMax=($app.Times|Select-Object -Skip 1|Measure-Object -Maximum).Maximum
                if($ApplyLoop){
                    Write-Host "$build Apply-to-paint ms, CPU and faults include all open/preview/apply cycles"
                }else{
                    Write-Host "$build first preview ms $($app.FirstMs) faults $($app.FirstFaults) first timed ms $($app.Times[0]) faults $($app.NextFaults) later max ms $laterMax faults $($faults-$app.NextFaults)"
                }
                Write-Host "$build slowest input $($at+1) send $($app.Input[$at]) ready $($app.Ready[$at]) paint $($app.Paint[$at])"
                foreach($metric in $metrics){
                    $sorted=@($app[$metric]|Sort-Object)
                    [pscustomobject]@{Build=$build;Metric=$metric;Runs=$Runs;Median=($sorted[$Runs/2-1]+$sorted[$Runs/2])/2;P95=$sorted[[math]::Ceiling($Runs*.95)-1];Max=$sorted[-1];ProcessCPUms=$cpu;PageFaults=$faults}
                }
            }
            if($ApplyLoop){
                # Observe release after both editors have finished the timed work.
                Start-Sleep -Milliseconds 1500
                foreach($build in $order){
                    $proc=$apps[$build].Process
                    $proc.Refresh()
                    Write-Host "$build after idle private MiB $([math]::Round($proc.PrivateMemorySize64/1MB,1)) working MiB $([math]::Round($proc.WorkingSet64/1MB,1))"
                    $hashes[$build]=Get-CanvasHash "$build-final"
                    if((Get-State).revision -ne $Runs){throw "Wrong revision $build"}
                }
                if($hashes.Baseline -ne $hashes.Candidate){throw "Apply loop image mismatch"}
            }
        } finally {
            if($period -eq 0){$null=[LayerTest]::timeEndPeriod(1)}
            foreach($app in $apps.Values){
                if($app.Main){
                    $null=[LayerTest]::SendMessage($app.Main,273,1121,0)
                    $null=[LayerTest]::PostMessage($app.Main,16,0,0)
                    if($ApplyLoop){
                        foreach($attempt in 1..50){
                            if($app.Process.WaitForExit(60)){break}
                            $dlg=[LayerTest]::GetLastActivePopup($app.Main)
                            if($dlg -and $dlg -ne $app.Main -and [LayerTest]::GetDlgItem($dlg,7)){
                                $null=[LayerTest]::PostMessage($dlg,273,7,0)
                                break
                            }
                        }
                    }
                }
                if(!$app.Process.WaitForExit(5000)){ $app.Process.Kill();$app.Process.WaitForExit() }
                $app.Process.Dispose()
            }
        }
        return
    }
    foreach($build in $order){
        $measurePreview=$WaitBoth -or ($WaitPreview -and $build -eq 'Candidate')
        $exe=if($build -eq 'Baseline'){$Baseline}else{$Candidate}
        $proc=Start-Process $exe -WindowStyle Hidden -ArgumentList ('"'+$dir+'\source.fw3edit"') -PassThru
        $hwnd=0
        try {
            Start-Sleep -Milliseconds 1800
            $hwnd=[IntPtr](& $ctl attach $proc.Id info|ConvertFrom-Json).hwnd
            if((Get-State).width -ne 4320){throw 'Missing canvas'}
            $view=[LayerTest]::FindWindowEx($hwnd,0,'FW3ImageEdit.Canvas',0)
            if(!$view){throw 'Missing view'}
            $shown=Get-CanvasHash "$build-shown"
            if($Rename -or $Opacity){
                Add-Type -AssemblyName UIAutomationClient,UIAutomationTypes
                $element=[Windows.Automation.AutomationElement]::FromHandle($view)
                $panel=[LayerTest]::FindWindowEx($hwnd,0,'Static',0)
                $null=[LayerTest]::SendMessage($hwnd,273,828,0)
                Set-LayerField 1010 '이름만'
                $null=[LayerTest]::SendMessage($hwnd,273,1120,0)
                if((Assert-Layer '이름만' 1) -ne $shown){throw 'Name-only edit changed pixels'}
                $null=[LayerTest]::SendMessage($hwnd,273,828,0)
                Set-LayerField 1011 '43'
                Start-Sleep -Milliseconds 600
                if($measurePreview){
                    [LayerTest]::WaitPreview($view,43)
                    if($PaintFrame){
                        $warm=[Diagnostics.Stopwatch]::StartNew()
                        $null=[LayerTest]::SendMessage($view,15,0,0)
                        Write-Host "Warm-up WM_PAINT ms $($warm.Elapsed.TotalMilliseconds)"
                    }
                }
                $proc.Refresh()
                $faultStart=[LayerTest]::PageFaults($proc.Handle)
                $start=$proc.TotalProcessorTime
                $timer=[Diagnostics.Stopwatch]::StartNew()
                $latency=[Collections.Generic.List[double]]::new()
                $paintTimes=[Collections.Generic.List[double]]::new()
                foreach($i in 1..$Runs){
                    if($Opacity){
                        $value=if($i -eq $Runs){43}elseif($i%10 -eq 0){100}else{($i*37)%100}
                        $tick=$timer.Elapsed.TotalMilliseconds
                        Set-LayerField 1011 "$value"
                        if($measurePreview){[LayerTest]::WaitPreview($view,$value)}
                        else{Start-Sleep -Milliseconds 80}
                        if($PaintFrame){
                            $paintStart=$timer.Elapsed.TotalMilliseconds
                            $null=[LayerTest]::SendMessage($view,15,0,0)
                            $paintTimes.Add($timer.Elapsed.TotalMilliseconds-$paintStart)
                        }
                        $latency.Add($timer.Elapsed.TotalMilliseconds-$tick)
                    }else{
                        Set-LayerField 1010 "작업 $i"
                        Start-Sleep -Milliseconds 55
                    }
                }
                Start-Sleep -Milliseconds 400
                $timer.Stop()
                $proc.Refresh()
                $cpu=($proc.TotalProcessorTime-$start).TotalMilliseconds
                $faults=[LayerTest]::PageFaults($proc.Handle)-$faultStart
                $peak=[math]::Round($proc.PeakWorkingSet64/1MB,1)
                if($measurePreview){
                    $first=$latency[0]
                    $slowest=1+$latency.IndexOf(($latency|Measure-Object -Maximum).Maximum)
                    $latency.Sort()
                    $median=($latency[[math]::Floor(($Runs-1)/2)]+$latency[[math]::Floor($Runs/2)])/2
                    Write-Host "Preview feedback ms first $first median $median p95 $($latency[[math]::Ceiling($Runs*.95)-1]) max $($latency[-1]) at input $slowest"
                    if($PaintFrame){
                        $paintTimes.Sort()
                        Write-Host "WM_PAINT ms median $(($paintTimes[$Runs/2-1]+$paintTimes[$Runs/2])/2) p95 $($paintTimes[[math]::Ceiling($Runs*.95)-1])"
                    }
                    if(!$element.Current.Name.Contains('미리보기 불투명도 43%, 일반')){throw 'UIA layer preview missing'}
                }
                if($Opacity){Set-LayerField 1010 "작업 $Runs"}
                $apply=[Diagnostics.Stopwatch]::StartNew()
                $null=[LayerTest]::SendMessage($hwnd,273,1120,0)
                if($measurePreview){
                    $sent=$apply.Elapsed.TotalMilliseconds
                    do {
                        $label=$element.Current.Name
                        if($label.Contains("레이어 2 작업 $Runs,") -and !$label.Contains("미리보기 불투명도")){break}
                        if($apply.ElapsedMilliseconds -gt 10000){throw "Apply timed out $label"}
                        [Threading.Thread]::Sleep(1)
                    }while($true)
                    $ready=$apply.Elapsed.TotalMilliseconds
                    $null=[LayerTest]::SendMessage($view,15,0,0)
                    Write-Host "$build Apply ms send $sent ready $ready total $($apply.Elapsed.TotalMilliseconds)"
                }
                $changed=Assert-Layer "작업 $Runs" 2
                if($changed -eq $shown){throw 'Lost opacity change'}
                $null=[LayerTest]::SendMessage($hwnd,273,205,0)
                if((Assert-Layer '이름만' 1) -ne $shown){throw 'Undo failed'}
                $null=[LayerTest]::SendMessage($hwnd,273,206,0)
                if((Assert-Layer "작업 $Runs" 2) -ne $changed){throw 'Redo failed'}
                $null=[LayerTest]::SendMessage($hwnd,273,828,0)
                Set-LayerField 1011 '80'
                Set-LayerField 1010 '취소'
                if($Opacity){
                    Start-Sleep -Milliseconds 400
                    $null=[LayerTest]::SendMessage($view,15,0,0)
                }
                $null=[LayerTest]::SendMessage($hwnd,273,1121,0)
                if((Assert-Layer "작업 $Runs" 2) -ne $changed){throw 'Cancel failed'}
                # Supersede in-flight previews, then apply a name while returning to the committed opacity.
                $null=[LayerTest]::SendMessage($hwnd,273,828,0)
                foreach($v in 50..65){Set-LayerField 1011 "$v";Start-Sleep -Milliseconds 32}
                Set-LayerField 1011 '43'
                Set-LayerField 1010 '확정'
                $null=[LayerTest]::SendMessage($hwnd,273,1120,0)
                Start-Sleep -Milliseconds 300
                if((Assert-Layer '확정' 3) -ne $changed){throw 'Stale opacity preview committed'}
                $null=[LayerTest]::SendMessage($hwnd,273,828,0)
                Set-LayerField 1010 ''
                $null=[LayerTest]::SendMessage($hwnd,273,1120,0)
                $null=[LayerTest]::SendMessage($hwnd,273,1121,0)
                if((Assert-Layer '확정' 3) -ne $changed){throw 'Empty layer name committed'}
                $hashes[$build]="$shown-$changed"
                [pscustomobject]@{Build=$build;Runs=$Runs;CPUms=$cpu;ElapsedMs=$timer.ElapsedMilliseconds;PeakMiB=$peak;PageFaults=$faults}
                continue
            }
            if($UndoLoop -or $EditAfterHide){[LayerTest]::FindLayerList($hwnd)}
            if($PrimeCanvas){$null=[LayerTest]::SendMessage($view,15,0,0)}
            $first=[LayerTest]::Toggle($hwnd,$view,402,$true)
            $hidden=Get-CanvasHash "$build-hidden"
            if(($shown -eq $hidden) -ne ($Lock.IsPresent -or $ZeroOpacity.IsPresent -or $Mask -eq 'Empty')){throw 'Unexpected layer result'}
            $hashes[$build]="$shown-$hidden"
            if($EditAfterHide){
                $list=[LayerTest]::LayerList
                $null=[LayerTest]::SendMessage($list,0x186,1,0)
                $null=[LayerTest]::SendMessage($hwnd,273,65536+401,0)
                if((Get-State).layer -ne 1){throw "Background selection failed"}
                $null=& $ctl attach $proc.Id brush 'stroke:21,100,100,smooth:167B72:2000,3700;2270,3700'
                if($LASTEXITCODE){throw 'Brush failed'}
                $painted=Get-CanvasHash "$build-painted"
                if($painted -eq $hidden){throw 'Missing background edit'}
                $null=& $ctl attach $proc.Id undo
                if($LASTEXITCODE -or (Get-CanvasHash "$build-restored") -ne $hidden){throw 'Undo damaged background'}
                $null=[LayerTest]::SendMessage($list,0x186,0,0)
                $null=[LayerTest]::SendMessage($hwnd,273,65536+401,0)
                if((Get-State).layer -ne 2){throw 'Top selection failed'}
                $null=[LayerTest]::Toggle($hwnd,$view,402,$false)
                if((Get-CanvasHash "$build-restored-top") -ne $shown){throw 'Restoring top layer damaged image'}
                $hashes[$build]+="-$painted"
                Write-Host "$build hidden layer, paint, undo and show matched"
                continue
            }
            $null=[LayerTest]::Toggle($hwnd,$view,402,$false)
            $proc.Refresh()
            if($Resources){Write-Resources 'start'}
            $cpu=$proc.TotalProcessorTime
            $pageStart=[LayerTest]::PageFaults($proc.Handle)
            $probes=[Collections.Generic.List[double]]::new()
            $hideTimes=[Collections.Generic.List[double]]::new()
            $showTimes=[Collections.Generic.List[double]]::new()
            if([LayerTest]::timeBeginPeriod(1)){throw 'Timer unavailable'}
            try {
                $times=foreach($i in 1..$Runs){
                    if($IdleMs){Start-Sleep -Milliseconds $IdleMs}
                    $id=if($UndoLoop){if($i%2){205}else{206}}else{402}
                    $elapsed=[LayerTest]::Toggle($hwnd,$view,$id,($i%2 -eq 1))
                    if($Resources -and ($i%250 -eq 0 -or $i -eq $Runs)){Write-Resources "$i"}
                    if($i%2){$hideTimes.Add($elapsed)}else{$showTimes.Add($elapsed)}
                    $elapsed
                    if($Probe){$probes.Add([LayerTest]::Worst)}
                }
            } finally {$null=[LayerTest]::timeEndPeriod(1)}
            $proc.Refresh()
            $ms=($proc.TotalProcessorTime-$cpu).TotalMilliseconds
            $faults=[LayerTest]::PageFaults($proc.Handle)-$pageStart
            Write-Host "$build faults $faults private MiB $([math]::Round($proc.PrivateMemorySize64/1MB,1))"
            $expectedRevision=if($UndoLoop){2}else{$Runs+2}
            if((Get-State).revision -ne $expectedRevision){throw 'Wrong toggle revision'}
            if($Resources){Start-Sleep -Milliseconds 3000;Write-Resources 'idle'}
            if((Get-CanvasHash "$build-after") -ne $shown){throw 'Toggle mismatch'}
            $null=[LayerTest]::Toggle($hwnd,$view,205,$true)
            if((Get-CanvasHash "$build-undo") -ne $hidden){throw 'Undo mismatch'}
            $null=[LayerTest]::Toggle($hwnd,$view,206,$false)
            if((Get-CanvasHash "$build-redo") -ne $shown){throw 'Redo mismatch'}
            if($Jump){
                foreach($index in 1,($Runs+2),0){
                    [LayerTest]::Jump($hwnd,$index)
                    $expected=if($index -eq 1){$hidden}else{$shown}
                    if((Get-CanvasHash "$build-jump-$index") -ne $expected -or (Get-State).revision -ne $index){
                        throw "History jump mismatch at $index"
                    }
                }
            }
            if($CheckRelease){
                # Capture memory before exporting a snapshot, which itself drops spare frames.
                $null=[LayerTest]::Toggle($hwnd,$view,402,$true)
                Start-Sleep -Milliseconds 1000
                $null=[LayerTest]::Toggle($hwnd,$view,402,$false)
                Start-Sleep -Milliseconds 1000
                $null=[LayerTest]::Toggle($hwnd,$view,402,$true)
                $proc.Refresh()
                $initial=$proc.PrivateMemorySize64
                Start-Sleep -Milliseconds 1000
                $proc.Refresh()
                $held=$proc.PrivateMemorySize64
                Start-Sleep -Milliseconds 2000
                $proc.Refresh()
                $released=$proc.PrivateMemorySize64
                Write-Host "$build private MiB after hide / 1s / 3s: $([math]::Round($initial/1MB,1)) / $([math]::Round($held/1MB,1)) / $([math]::Round($released/1MB,1))"
                if($released -gt $initial-100MB){throw 'Composite still retained after 3 seconds'}
                if((Get-CanvasHash "$build-after-expiration") -ne $hidden){throw 'Expired hidden image changed'}
                $null=[LayerTest]::Toggle($hwnd,$view,402,$false)
                if((Get-CanvasHash "$build-rebuilt") -ne $shown){throw 'Expired composite rebuild mismatch'}
            }
            $hideTimes.Sort()
            $showTimes.Sort()
            $lo=[int][Math]::Floor(($Runs/2-1)/2)
            $hi=[int][Math]::Floor($Runs/4)
            Write-Host "$build hide/undo median $(($hideTimes[$lo]+$hideTimes[$hi])/2) show/redo median $(($showTimes[$lo]+$showTimes[$hi])/2)"
            $sorted=@($times|Sort-Object)
            if($Probe){
                $probes.Sort()
                Write-Host "$build WM_NULL per-toggle worst (ms) median $($probes[$Runs/2]) p95 $($probes[[math]::Ceiling($Runs*.95)-1]) max $($probes[-1])"
            }
            [pscustomobject]@{Build=$build;Mask=$Mask;First=$first;Runs=$Runs;Median=($sorted[$Runs/2-1]+$sorted[$Runs/2])/2;P95=$sorted[[math]::Ceiling($Runs*0.95)-1];Max=$sorted[-1];CPUms=$ms;PeakMiB=[math]::Round($proc.PeakWorkingSet64/1MB,1)}
        } finally {
            if($hwnd){
                $null=[LayerTest]::PostMessage($hwnd,16,0,0)
                foreach($i in 1..50){
                    if($proc.WaitForExit(60)){break}
                    $dlg=[LayerTest]::GetLastActivePopup($hwnd)
                    if($dlg -and $dlg -ne $hwnd -and [LayerTest]::GetDlgItem($dlg,7)){
                        $null=[LayerTest]::PostMessage($dlg,273,7,0)
                        break
                    }
                }
            }
            if(!$proc.WaitForExit(3000)){throw "QA PID $($proc.Id) did not exit"}
            $proc.Dispose()
        }
    }
    if($hashes.Baseline -ne $hashes.Candidate){throw 'Different output hashes'}
} finally {
    Remove-Item -LiteralPath $dir.FullName -Recurse -Force
}
