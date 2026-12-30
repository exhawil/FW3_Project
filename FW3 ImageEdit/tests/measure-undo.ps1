param([string]$Baseline="$PSScriptRoot/../build/pre-tiles/FW3ImageEdit.exe",
      [string]$Candidate="$PSScriptRoot/../build/Release/FW3ImageEdit.exe",
      [ValidateRange(1,1024)][int]$BrushSize=12,[switch]$Sweep,[switch]$Retrace,[switch]$Offscreen,[ValidateRange(100,1000)][int]$Samples=100,[switch]$ActualSize,[switch]$Pointer,[switch]$Short,[switch]$Layered,[switch]$PaintFrame,[switch]$Reverse,[switch]$Repeat,[switch]$Soft,[switch]$Gradient,[ValidateRange(0,16)][int]$SweepStep=0,[ValidateRange(1,100)][int]$SoftOpacity=70,[switch]$Ellipse,[switch]$Rectangle,[switch]$WarmOutline,[switch]$Advance,[ValidateSet(0,120,240)][int]$Rate=0,[switch]$Timeline)
$ErrorActionPreference='Stop'
if($Timeline -and !$Rate){throw 'Timeline requires Rate and the timing test executable as Candidate'}
if($Rate -and (!$Pointer -or !$Offscreen -or $PaintFrame)){throw 'Rate requires Pointer and Offscreen without forced PaintFrame'}
if($Advance -and (!$Short -or !$Pointer -or $Sweep -or $Retrace)){throw 'Advance requires Short pointer movement only'}
if($WarmOutline -and (!$Pointer -or !($Rectangle -or $Ellipse))){throw 'WarmOutline requires pointer and a selection shape'}
if($Ellipse -and $Rectangle){throw 'Choose one selection shape'}
if($PSBoundParameters.ContainsKey('SoftOpacity') -and !$Soft){throw 'SoftOpacity requires Soft'}
if($SweepStep -and !$Sweep){throw 'SweepStep requires Sweep'}
if($Sweep -and (!$Pointer -or $Short -or $Retrace)){throw 'Sweep requires Pointer and excludes Short and Retrace'}
$ctl=(Resolve-Path "$PSScriptRoot/../../FW3 CLI_Set/build/release/Release/fw3-control.exe").Path
$cli=(Resolve-Path "$PSScriptRoot/../build/Release/fw3imgedit.exe").Path
Add-Type @'
using System;
using System.Runtime.InteropServices;
public static class HistoryTest {
[StructLayout(LayoutKind.Sequential)]public struct Rect {public int x,y,w,h;}
[DllImport("user32.dll")]public static extern bool GetClientRect(IntPtr h,out Rect r);
[DllImport("user32.dll")]public static extern bool GetUpdateRect(IntPtr h,out Rect r,bool erase);
[DllImport("user32.dll")]public static extern bool GetWindowRect(IntPtr h,out Rect r);
[DllImport("user32.dll")]public static extern bool SetWindowPos(IntPtr h,IntPtr after,int x,int y,int w,int height,int flags);
[DllImport("user32.dll")]public static extern int GetSystemMetrics(int index);
[DllImport("user32.dll")]public static extern bool UpdateWindow(IntPtr view);
[DllImport("user32.dll")]static extern bool InvalidateRect(IntPtr view,IntPtr rect,bool erase);
[DllImport("kernel32.dll")]static extern long GetTickCount64();
public static void WarmOutline(IntPtr view){
    // Measure two complete cycles. The first can include pixels prepared
    // during tool selection, whereas the second should be fully warm.
    var seen=new int[8];
    double[] elapsed=new double[2];
    int count=0;
    for(int i=0;i<32 && count<16;i++){
        System.Threading.Thread.Sleep(90-(int)(GetTickCount64()%85));
        long tick=GetTickCount64()/85;
        int phase=(int)(tick%8);
        if(seen[phase]>=2)continue;
        long start=System.Diagnostics.Stopwatch.GetTimestamp();
        if(!InvalidateRect(view,IntPtr.Zero,false))throw new Exception("Invalidate canvas");
        UpdateWindow(view);
        SendMessage(view,0,0,0);
        double ms=(System.Diagnostics.Stopwatch.GetTimestamp()-start)*1000.0/System.Diagnostics.Stopwatch.Frequency;
        if(GetTickCount64()/85!=tick)continue;
        elapsed[seen[phase]++]+=ms;
        count++;
    }
    if(count!=16)throw new Exception("Incomplete outline phase sample");
    Console.WriteLine("Mean first/second pass across 8 phases {0:F3}/{1:F3} ms",elapsed[0]/8,elapsed[1]/8);
}
[DllImport("user32.dll")]public static extern IntPtr GetWindowDpiAwarenessContext(IntPtr hwnd);
[DllImport("user32.dll")]public static extern IntPtr SetThreadDpiAwarenessContext(IntPtr context);
[StructLayout(LayoutKind.Sequential)]struct Gui {
    public int size,flags;
    public IntPtr active,focus,capture,menu,move,caret;
    public Rect bounds;
}
[DllImport("user32.dll")]static extern uint GetWindowThreadProcessId(IntPtr hwnd,IntPtr pid);
[DllImport("user32.dll")]static extern bool GetGUIThreadInfo(uint thread,ref Gui state);
static void CheckCapture(IntPtr view){
    Gui state=new Gui();
    state.size=Marshal.SizeOf<Gui>();
    if(!GetGUIThreadInfo(GetWindowThreadProcessId(view,IntPtr.Zero),ref state)||state.capture!=view)
        throw new Exception("Drag interrupted: canvas does not own pointer capture");
}
[DllImport("user32.dll")]static extern IntPtr GetWindow(IntPtr h,int cmd);
[DllImport("user32.dll",CharSet=CharSet.Unicode,EntryPoint="SendMessageW")]static extern IntPtr Set(IntPtr h,int msg,int w,string text);
[DllImport("user32.dll",CharSet=CharSet.Unicode)]static extern int GetWindowText(IntPtr view,System.Text.StringBuilder text,int n);
public static void CheckBrushSize(IntPtr view,int size){
    var name=new System.Text.StringBuilder(1024);
    for(int i=0;i<100;i++){
        if(GetWindowText(view,name,name.Capacity)>0 && name.ToString().Contains("브러시 원형 "+size+" 픽셀"))return;
        System.Threading.Thread.Sleep(20);
    }
    throw new Exception("Unexpected brush, expected "+size+" px: "+name);
}
[DllImport("user32.dll",CharSet=CharSet.Unicode,EntryPoint="SendMessageW")]
static extern IntPtr Read(IntPtr field,int msg,int capacity,System.Text.StringBuilder value);
public static void CheckSoft(IntPtr pane,int opacity){
    foreach(int id in new[]{1181,1182}){
        var value=new System.Text.StringBuilder(32);
        var field=GetDlgItem(pane,id);
        Read(field,13,value.Capacity,value);
        if(value.ToString()!=(id==1181?opacity.ToString():"30"))
            throw new Exception("Unexpected brush option "+id+" field "+field+" value "+value);
    }
}
public static IntPtr SetBrush(IntPtr main,int size,bool soft,int opacity){
    SendMessage(main,273,207,0);
    for(var child=GetWindow(main,5);child!=IntPtr.Zero;child=GetWindow(child,2)){
        var field=GetDlgItem(child,1183);
        if(field==IntPtr.Zero)continue;
        if(Set(field,12,0,size.ToString())==IntPtr.Zero)throw new Exception("Brush size failed");
        SendMessage(child,273,1183+(768<<16),0);
        if(soft){
            Set(GetDlgItem(child,1181),12,0,opacity.ToString());
            Set(GetDlgItem(child,1182),12,0,"30");
            CheckSoft(child,opacity);
        }
        return child;
    }
    throw new Exception("Brush options missing");
}
public static void SelectRegion(IntPtr main,IntPtr view,bool ellipse){
    SendMessage(main,273,308,0);
    SendMessage(main,273,ellipse?218:209,0);
    if(!GetClientRect(view,out Rect box))throw new Exception("Canvas size");
    int cx=box.w/2,cy=box.h/2,rx=box.h*22/100,ry=box.h*38/100;
    int start=cx-rx+((cy-ry)<<16),end=cx+rx+((cy+ry)<<16);
    SendMessage(view,513,1,start);
    SendMessage(view,512,1,end);
    SendMessage(view,514,0,end);
    var name=new System.Text.StringBuilder(1024);
    for(int i=0;i<500;i++){
        GetWindowText(view,name,name.Capacity);
        var match=System.Text.RegularExpressions.Regex.Match(name.ToString(),@"선택 (\d+) × (\d+)");
        if(match.Success){
            int width=int.Parse(match.Groups[1].Value),height=int.Parse(match.Groups[2].Value);
            if(Math.Abs((double)height/width-(double)ry/rx)>.03)
                throw new Exception("Selection aspect differs from requested drag: "+match.Value);
            Console.WriteLine((ellipse?"Ellipse ":"Rectangle ")+match.Value);
            return;
        }
        System.Threading.Thread.Sleep(20);
    }
    throw new Exception("Missing selection: "+name);
}
// Return timestamps include cross-process callback dispatch. The sender
// keeps its own clock even if the receiver has unfinished moves.
delegate void Reply(IntPtr window,uint message,UIntPtr index,IntPtr result);
[DllImport("user32.dll",EntryPoint="SendMessageCallbackW")]static extern bool SendAsync(IntPtr window,uint msg,UIntPtr keys,IntPtr point,Reply callback,UIntPtr index);
[DllImport("user32.dll",EntryPoint="PeekMessageW")]static extern bool Pump(IntPtr msg,IntPtr hwnd,uint min,uint max,uint flags);
static int outstanding,peak,next;
static long[] finished;
static bool badOrder;
static readonly Reply callback=OnReply;
static void OnReply(IntPtr window,uint message,UIntPtr index,IntPtr result){
    int i=(int)index;
    finished[i]=System.Diagnostics.Stopwatch.GetTimestamp();
    if(i!=next++)badOrder=true;
    outstanding--;
}
static long[] sent;
static int[] points;
static void Report(string label,double[] t){
    Array.Sort(t);
    int n=t.Length;
    Console.WriteLine("{0} n {1} median/p95/p99/max {2:F4}/{3:F4}/{4:F4}/{5:F4} ms",label,n,
        (t[(n-1)/2]+t[n/2])/2,t[(int)Math.Ceiling(n*.95)-1],t[(int)Math.Ceiling(n*.99)-1],t[n-1]);
}
public static void Timeline(string path){
    int n=sent.Length-10;
    double ms=1000.0/System.Diagnostics.Stopwatch.Frequency;
    var move=new double[n];
    var wait=new double[n];
    var reply=new double[n];
    var paints=new System.Collections.Generic.List<double>();
    int i=0,during=0,late=0,latePaint=0;
    long paintStart=0,paintEnd=0;
    foreach(var line in System.IO.File.ReadLines(path)){
        var f=line.Split(',');
        long from=long.Parse(f[2]),to=long.Parse(f[3]);
        if(to<from)throw new Exception("Incomplete handler interval");
        if(f[0]=="15"){
            paintStart=from;paintEnd=to;
            if(i>=10)paints.Add((to-from)*ms);
            continue;
        }
        if(i>=sent.Length||int.Parse(f[1])!=points[i]||sent[i]>from||finished[i]<to)
            throw new Exception("Unmatched pointer timestamp or position at "+i);
        if(i>=10){
            move[i-10]=(to-from)*ms;
            wait[i-10]=(from-sent[i])*ms;
            reply[i-10]=(finished[i]-to)*ms;
            bool busy=paintStart<=sent[i]&&sent[i]<paintEnd;
            if(busy)during++;
            if((finished[i]-sent[i])*ms>4.0){late++;if(busy)latePaint++;}
        }
        i++;
    }
    if(i!=sent.Length||paints.Count==0)throw new Exception("Incomplete canvas trace");
    Report("Canvas move",move);
    Report("Canvas wait",wait);
    Report("Callback wait",reply);
    Report("Canvas paint",paints.ToArray());
    Console.WriteLine("Sent during preceding paint {0}/{1}, among responses over 4ms {2}/{3}",during,n,latePaint,late);
}
static double[] Paced(IntPtr view,int[] positions,int rate){
    int count=positions.Length;
    points=positions;
    sent=new long[count];
    finished=new long[count];
    outstanding=peak=next=0;
    badOrder=false;
    long freq=System.Diagnostics.Stopwatch.Frequency;
    double ms=1000.0/freq;
    var buffer=Marshal.AllocHGlobal(64);
    long start=System.Diagnostics.Stopwatch.GetTimestamp();
    try {
        int i=0;
        while(i<count || outstanding>0){
            Pump(buffer,IntPtr.Zero,0,0,0);
            long now=System.Diagnostics.Stopwatch.GetTimestamp();
            if(now-start>freq*(30+count/rate))throw new Exception("Move callback timeout");
            if(i<count && now>=start+i*freq/rate){
                sent[i]=now;
                outstanding++;
                if(!SendAsync(view,512,(UIntPtr)1,(IntPtr)positions[i],callback,(UIntPtr)i))throw new Exception("Send move");
                peak=Math.Max(peak,outstanding);
                i++;
            } else System.Threading.Thread.SpinWait(128);
        }
    } finally {Marshal.FreeHGlobal(buffer);}
    if(next!=count||badOrder)throw new Exception("Move callback order or count");
    var total=new double[count-10];
    var delay=new double[count-10];
    var response=new double[count-10];
    for(int i=10;i<count;i++){
        long due=start+i*freq/rate;
        total[i-10]=(finished[i]-due)*ms;
        delay[i-10]=(sent[i]-due)*ms;
        response[i-10]=(finished[i]-sent[i])*ms;
    }
    Array.Sort(delay);
    Array.Sort(response);
    int p95=(int)Math.Ceiling(total.Length*.95)-1,p99=(int)Math.Ceiling(total.Length*.99)-1;
    Console.WriteLine("Rate {0} Hz, peak pending {1}, sender delay p95/p99 {2:F4}/{3:F4} ms, response p95/p99 {4:F4}/{5:F4} ms",
        rate,peak,delay[p95],delay[p99],response[p95],response[p99]);
    return total;
}
public static long Damage,Frames;
public static double[] Drag(IntPtr main,IntPtr view,bool small,bool paint,bool actualSize,bool offscreen,int samples,bool retrace,bool sweep,int sweepStep,bool advance,int rate){
    Damage=Frames=0;
    SendMessage(main,273,207,0);
    SendMessage(main,273,actualSize?309:308,0);
    SendMessage(view,15,0,0);
    if(!GetClientRect(view,out Rect box))throw new Exception("Canvas size");
    Console.WriteLine("Drag viewport {0}x{1}",box.w,box.h);
    int radius=Math.Min(box.w*4/10,box.h/4);
    if(sweepStep>0 && (samples+10)*sweepStep-radius>=box.h/2)
        throw new Exception("SweepStep moves beyond the viewport");
    int stride=small?3:radius;
    int pos=box.w/2-stride+((box.h/2-stride)<<16);
    SendMessage(view,513,1,pos);
    if(offscreen)CheckCapture(view);
    var positions=rate>0?new int[samples+10]:null;
    var times=new double[samples];
    var dispatch=new double[samples];
    var refresh=new double[samples];
    for(int i=0;i<samples+10;i++){
        int sign=(i%2==0)?1:-1;
        int x=small?((i%220<110?i%110:109-i%110)-55)*Math.Min(8,radius/56):sign*(radius-i%19);
        int y=small?sign*3:sign*(radius-i%43);
        if(advance) y+=-radius+2*radius*(i+1)/(samples+10);
        // Zigzag across the fitted portrait, moving to fresh rows each time.
        if(sweep){
            x=sign*radius;
            // Fixed spacing keeps the first N input positions identical across sample counts.
            y=-radius+(sweepStep>0?sweepStep*(i+1):2*radius*(i+1)/(samples+10));
        }
        if(retrace){x=sign*stride;y=sign*stride;}
        pos=box.w/2+x+((box.h/2+y)<<16);
        if(rate>0){positions[i]=pos;continue;}
        long start=System.Diagnostics.Stopwatch.GetTimestamp();
        SendMessage(view,512,1,pos);
        long sent=System.Diagnostics.Stopwatch.GetTimestamp();
        if(i>=10 && GetUpdateRect(view,out Rect update,false)){
            Damage+=(long)(update.w-update.x)*(update.h-update.y);
            Frames++;
        }
        if(paint){
            if(offscreen){
                UpdateWindow(view);
                SendMessage(view,0,0,0); // wait for an already dispatched paint
            }
            else SendMessage(view,15,0,0);
        }
        if(i>=10){
            long done=System.Diagnostics.Stopwatch.GetTimestamp();
            double ms=1000.0/System.Diagnostics.Stopwatch.Frequency;
            dispatch[i-10]=(sent-start)*ms;
            refresh[i-10]=(done-sent)*ms;
            times[i-10]=(done-start)*ms;
        }
    }
    if(rate>0)times=Paced(view,positions,rate);
    if(offscreen)CheckCapture(view);
    SendMessage(view,514,0,pos);
    if(rate>0)return times;
    Array.Sort(dispatch);
    Array.Sort(refresh);
    int lo=(samples-1)/2,hi=samples/2,p95=(int)Math.Ceiling(samples*.95)-1;
    Console.WriteLine("Move message median/p95 {0:F4}/{1:F4} ms, subsequent update median/p95 {2:F4}/{3:F4} ms",
        (dispatch[lo]+dispatch[hi])/2,dispatch[p95],(refresh[lo]+refresh[hi])/2,refresh[p95]);
    int p99=(int)Math.Ceiling(samples*.99)-1;
    Console.WriteLine("Move message p99 {0:F4} ms, subsequent update p99 {1:F4} ms",
        dispatch[p99],refresh[p99]);
    return times;
}
[DllImport("user32.dll",CharSet=CharSet.Unicode)]public static extern IntPtr FindWindowEx(IntPtr parent,IntPtr after,string cls,IntPtr title);
[DllImport("user32.dll")]public static extern IntPtr GetLastActivePopup(IntPtr h);
[DllImport("user32.dll")]public static extern IntPtr SendMessage(IntPtr h,int m,int w,int l);
[DllImport("user32.dll")]public static extern bool PostMessage(IntPtr h,int m,int w,int l);
[DllImport("user32.dll")]public static extern IntPtr GetDlgItem(IntPtr h,int id);
}
'@
function Get-State { & $ctl attach $proc.Id canvas info|ConvertFrom-Json }
function Get-CanvasHash($name) {
    $null=& $ctl attach $proc.Id canvas snapshot "$dir/$name.png"
    if($LASTEXITCODE){throw "Snapshot failed $name"}
    (Get-FileHash "$dir/$name.png").Hash
}
$dir=New-Item -ItemType Directory -Path "$PSScriptRoot/../build/undo-$([guid]::NewGuid().ToString('N'))"
try {
    $layers=@()
    if($Layered){$layers=@('layer-add:Paint','fill:803388CC')}
    if($Gradient){$layers+='gradient:linear:80306090:F0D0E0F0:0,0,4319,0'}
    $null=& $cli new 4320 7680 FF334455 "$dir/source.fw3edit" @layers
    if($LASTEXITCODE){throw 'Fixture failed'}
    $order=if($Reverse){'Candidate','Baseline'}else{'Baseline','Candidate'}
    $expected=$null
    foreach($build in $order){
        $exe=if($build -eq 'Baseline'){$Baseline}else{$Candidate}
        $options=@{}
        if($Timeline -and $build -eq 'Candidate'){$options.Environment=@{FW3_TEST_TIMELINE="$dir/timing.csv"}}
        $proc=Start-Process $exe @options -WindowStyle Hidden -ArgumentList ('"'+$dir+'\source.fw3edit"') -PassThru
        $hwnd=0
        $moved=$false
        $oldDpi=[IntPtr]::Zero
        try {
            Start-Sleep -Milliseconds 2000
            $hwnd=[IntPtr](& $ctl attach $proc.Id info|ConvertFrom-Json).hwnd
            if((Get-State).width -ne 4320){throw 'Missing canvas'}
            $view=[HistoryTest]::FindWindowEx($hwnd,0,'FW3ImageEdit.Canvas',0)
            $oldDpi=[HistoryTest]::SetThreadDpiAwarenessContext([HistoryTest]::GetWindowDpiAwarenessContext($view))
            if($Offscreen){
                if(!$Pointer){throw 'Offscreen requires Pointer'}
                $old=New-Object HistoryTest+Rect
                if(![HistoryTest]::GetWindowRect($hwnd,[ref]$old)){throw 'Window bounds'}
                $x=[HistoryTest]::GetSystemMetrics(76)-($old.w-$old.x)-100
                # Show without activation outside the virtual desktop for real invalidation.
                $moved=[HistoryTest]::SetWindowPos($hwnd,0,$x,$old.y,0,0,85)
                if(!$moved){throw 'Offscreen placement failed'}
                Start-Sleep -Milliseconds 300
            }
            $bounds=New-Object HistoryTest+Rect
            if($view -eq [IntPtr]::Zero -or ![HistoryTest]::GetClientRect($view,[ref]$bounds) -or $bounds.w -le 0 -or $bounds.h -le 0){throw 'Missing view'}
            Write-Host "$build canvas $($bounds.w)x$($bounds.h)"
            if($PaintFrame -or $Rate){$null=[HistoryTest]::SendMessage($view,15,0,0)}
            if($Ellipse -or $Rectangle){[HistoryTest]::SelectRegion($hwnd,$view,$Ellipse.IsPresent)}
            $empty=Get-CanvasHash "$build-empty"
            $proc.Refresh()
            if($Pointer){
                $pane=[HistoryTest]::SetBrush($hwnd,$BrushSize,$Soft.IsPresent,$SoftOpacity)
                if($WarmOutline){
                    [HistoryTest]::WarmOutline($view)
                    $proc.Refresh()
                    Write-Host "$build warmed private MiB $([math]::Round($proc.PrivateMemorySize64/1MB,2))"
                }
                $beforeBytes=$proc.PrivateMemorySize64
                $cpu=$proc.TotalProcessorTime
                $moves=[HistoryTest]::Drag($hwnd,$view,$Short.IsPresent,$PaintFrame.IsPresent,$ActualSize.IsPresent,$Offscreen.IsPresent,$Samples,$Retrace.IsPresent,$Sweep.IsPresent,$SweepStep,$Advance.IsPresent,$Rate)
                $proc.Refresh()
                if($Timeline -and $build -eq 'Candidate'){[HistoryTest]::Timeline("$dir/timing.csv")}
                $ms=($proc.TotalProcessorTime-$cpu).TotalMilliseconds
                $privateMiB=[math]::Round($proc.PrivateMemorySize64/1MB,2)
                $growthMiB=[math]::Round(($proc.PrivateMemorySize64-$beforeBytes)/1MB,2)
                if($Soft){[HistoryTest]::CheckSoft($pane,$SoftOpacity)}
                [HistoryTest]::CheckBrushSize($view,$BrushSize)
                $painted=Get-CanvasHash "$build-drag"
                if(!$expected){$expected=$painted}
                $state=Get-State
                if($painted -eq $empty -or $painted -ne $expected -or $state.revision -ne 1){
                    throw "Pointer stroke mismatch unchanged=$($painted -eq $empty) identical=$($painted -eq $expected) revision=$($state.revision) frames=$([HistoryTest]::Frames)"
                }
                $null=[HistoryTest]::SendMessage($hwnd,273,205,0)
                if((Get-CanvasHash "$build-undone") -ne $empty){throw 'Pointer undo mismatch'}
                $null=[HistoryTest]::SendMessage($hwnd,273,206,0)
                if((Get-CanvasHash "$build-redone") -ne $painted){throw 'Pointer redo mismatch'}
                $sorted=@($moves|Sort-Object)
                if(!$Rate){
                    Write-Host "$build invalidated frames $([HistoryTest]::Frames) mean observed viewport percent $([math]::Round(100*[HistoryTest]::Damage/([math]::Max(1L,[HistoryTest]::Frames)*$bounds.w*$bounds.h),4))"
                    if($Offscreen -and !$Retrace -and [HistoryTest]::Frames -eq 0){throw "No canvas invalidation observed"}
                }
                $lo=[int][math]::Floor(($Samples-1)/2)
                $hi=[int][math]::Floor($Samples/2)
                [pscustomobject]@{Build=$build;Samples=$Samples;Median=($sorted[$lo]+$sorted[$hi])/2;P95=$sorted[[math]::Ceiling($Samples*.95)-1];P99=$sorted[[math]::Ceiling($Samples*.99)-1];Max=$sorted[-1];CPUms=$ms;PrivateMiB=$privateMiB;GrowthMiB=$growthMiB;Hash=$painted}
                continue
            }
            $initial=$proc.PrivateMemorySize64
            $timer=[Diagnostics.Stopwatch]::StartNew()
            $count=if($Repeat){1}else{100}
            for($i=0;$i -lt $count;$i++) {
                $start=($i*37)%313
                $end=4319-(($i*53)%281)
                $width=@(1,3,6,8,9,17,24,25)[$i%8]
                $tip=@('smooth','ink','flat')[$i%3]
                $color=if($i%2){'D9BB2266'}else{'AFE3CC33'}
                $op="stroke:$width,80,70,$($tip):$($color):$start,0;$end,7679"
                if($Repeat){$op="stroke:17,80,70,smooth:D9BB2266:8,12;4312,7669"}
                if($Short){$op="stroke:17,80,70,smooth:$($color):2011,3701;2132,3825"}
                $null=& $ctl attach $proc.Id brush $op
                if($LASTEXITCODE){throw "Stroke $i failed"}
                if($PaintFrame -or $Rate){$null=[HistoryTest]::SendMessage($view,15,0,0)}
            }
            $timer.Stop()
            $proc.Refresh()
            $delta=$proc.PrivateMemorySize64-$initial
            if((Get-State).revision -ne $count){throw 'Lost stroke'}
            $painted=Get-CanvasHash "$build-painted"
            if(!$expected){$expected=$painted}
            if($painted -ne $expected -or $painted -eq $empty){throw 'Brush result changed'}
            $proc.Refresh()
            $cpu=$proc.TotalProcessorTime
            $times=foreach($i in 1..100){
                $id=if($Repeat -and !($i%2)){206}else{205}
                $watch=[Diagnostics.Stopwatch]::StartNew()
                $null=[HistoryTest]::SendMessage($hwnd,273,$id,0)
                if($PaintFrame -or $Rate){$null=[HistoryTest]::SendMessage($view,15,0,0)}
                $watch.Elapsed.TotalMilliseconds
            }
            $proc.Refresh()
            $cpuMs=($proc.TotalProcessorTime-$cpu).TotalMilliseconds
            if($Repeat){
                if((Get-State).revision -ne 1 -or (Get-CanvasHash "$build-after") -ne $painted){throw 'Loop mismatch'}
                $null=[HistoryTest]::SendMessage($hwnd,273,205,0)
            }
            $left=(Get-State).revision
            if(!$left -and (Get-CanvasHash "$build-undone") -ne $empty){throw 'Undo pixels differ'}
            foreach($i in 1..$count){$null=[HistoryTest]::SendMessage($hwnd,273,206,0)}
            if((Get-State).revision -ne $count -or (Get-CanvasHash "$build-redone") -ne $painted){throw 'Redo mismatch'}
            $sorted=@($times|Sort-Object)
            [pscustomobject]@{Build=$build;UndoCount=$count-$left;PrivateGrowthMiB=[math]::Round($delta/1MB,1)
                DrawWithIpcMs=$timer.ElapsedMilliseconds;UndoMs=($times|Measure-Object -Sum).Sum;Hash=$painted
                Median=($sorted[49]+$sorted[50])/2;P95=$sorted[94];Max=$sorted[-1];CPUms=$cpuMs}
            if(($build -eq 'Candidate' -or $Repeat) -and $left){throw 'History truncated'}
        } finally {
            if($moved){$null=[HistoryTest]::SetWindowPos($hwnd,0,$old.x,$old.y,0,0,149)}
            if($oldDpi -ne [IntPtr]::Zero){$null=[HistoryTest]::SetThreadDpiAwarenessContext($oldDpi)}
            if($hwnd){
                $null=[HistoryTest]::PostMessage($hwnd,16,0,0)
                foreach($i in 1..50){
                    if($proc.WaitForExit(60)){break}
                    $dlg=[HistoryTest]::GetLastActivePopup($hwnd)
                    if($dlg -and $dlg -ne $hwnd -and [HistoryTest]::GetDlgItem($dlg,7)){
                        $null=[HistoryTest]::PostMessage($dlg,273,7,0)
                        break
                    }
                }
            }
            if(!$proc.WaitForExit(3000)){throw "QA PID $($proc.Id) did not exit"}
            $proc.Dispose()
        }
    }
} finally {
    Remove-Item -LiteralPath $dir.FullName -Recurse -Force
}
