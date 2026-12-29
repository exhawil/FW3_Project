param([string]$Baseline="$PSScriptRoot/../build/pre-zoomtiles/FW3ImageEdit.exe",
      [string]$Candidate="$PSScriptRoot/../build/Release/FW3ImageEdit.exe",
      [ValidateRange(10,10000)][int]$Frames=120,[switch]$Edit,[switch]$Reverse,
      [ValidateSet('Baseline','Candidate','Both')][string]$Only='Both',[switch]$TraceResources,
      [ValidateRange(0,120)][int]$IdleSeconds=0,[ValidateRange(0,120)][int]$WakeSeconds=0)
if($Edit -and ($Frames%2)){throw 'Editing requires an even number of frames'}
$ErrorActionPreference='Stop'
$ctl=(Resolve-Path "$PSScriptRoot/../../FW3 CLI_Set/build/release/Release/fw3-control.exe").Path
$cli=(Resolve-Path "$PSScriptRoot/../build/Release/fw3imgedit.exe").Path
Add-Type @'
using System;
using System.Diagnostics;
using System.Runtime.InteropServices;
public static class FrameTest {
    [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr window,IntPtr pid);
    [DllImport("kernel32.dll")] static extern IntPtr OpenThread(uint access,bool inherit,uint id);
    [DllImport("kernel32.dll")] static extern bool QueryThreadCycleTime(IntPtr thread,out ulong cycles);
    [DllImport("kernel32.dll")] static extern bool CloseHandle(IntPtr handle);
    public static string Activity(IntPtr main,int seconds){
        var thread=OpenThread(0x800,false,GetWindowThreadProcessId(main,IntPtr.Zero));
        var active=new System.Collections.Generic.List<long>();
        try {
            if(!QueryThreadCycleTime(thread,out ulong start))throw new Exception("Can't read editor thread");
            var timer=Stopwatch.StartNew();
            ulong prev=start;
            while(timer.ElapsedMilliseconds<seconds*1000){
                System.Threading.Thread.Sleep(50);
                if(!QueryThreadCycleTime(thread,out ulong now))throw new Exception("Can't sample editor thread");
                if(now!=prev)active.Add(timer.ElapsedMilliseconds);
                prev=now;
            }
            return "UI thread cycles "+(prev-start)+", active samples "+active.Count+" at ms "+string.Join(",",active);
        }finally{if(thread!=IntPtr.Zero)CloseHandle(thread);}
    }
    [DllImport("kernel32.dll")] static extern int PssCaptureSnapshot(IntPtr process,int flags,int context,out IntPtr snapshot);
    [DllImport("kernel32.dll")] static extern int PssFreeSnapshot(IntPtr owner,IntPtr snapshot);
    [DllImport("kernel32.dll")] static extern int PssWalkMarkerCreate(IntPtr allocator,out IntPtr marker);
    [DllImport("kernel32.dll")] static extern int PssWalkMarkerFree(IntPtr marker);
    [DllImport("kernel32.dll")] static extern int PssWalkSnapshot(IntPtr snapshot,int kind,IntPtr marker,IntPtr data,int size);
    [StructLayout(LayoutKind.Sequential)] struct HandleInfo {
        public IntPtr handle;
        public int flags,type;
        public System.Runtime.InteropServices.ComTypes.FILETIME captured;
        public uint attributes,access,handles,pointers,paged,nonpaged;
        public System.Runtime.InteropServices.ComTypes.FILETIME created;
        public ushort typeLength;
        public IntPtr typeName;
        public ushort nameLength;
        public IntPtr name;
        // Largest member of PSS_HANDLE_ENTRY.TypeSpecificInformation (Thread).
        public uint exitStatus;
        public IntPtr teb;
        public uint processId,threadId;
        public UIntPtr affinity;
        public int priority,basePriority;
        public IntPtr startAddress;
    }
    // Compare type counts only. Do not record object names or target data.
    public static System.Collections.Generic.Dictionary<string,int> Types(Process child){
        var counts=new System.Collections.Generic.Dictionary<string,int>();
        IntPtr snapshot,marker=IntPtr.Zero,data=IntPtr.Zero;
        int error=PssCaptureSnapshot(child.Handle,0x1c,0,out snapshot);
        if(error!=0)throw new System.ComponentModel.Win32Exception(error);
        try{
            error=PssWalkMarkerCreate(IntPtr.Zero,out marker);
            if(error!=0)throw new System.ComponentModel.Win32Exception(error);
            int size=Marshal.SizeOf<HandleInfo>();
            data=Marshal.AllocHGlobal(size);
            while((error=PssWalkSnapshot(snapshot,2,marker,data,size))==0){
                var entry=Marshal.PtrToStructure<HandleInfo>(data);
                string type=entry.typeName==IntPtr.Zero?"Other":Marshal.PtrToStringUni(entry.typeName,entry.typeLength/2).TrimEnd('\0');
                counts.TryGetValue(type,out int n);
                counts[type]=n+1;
            }
            if(error!=259)throw new System.ComponentModel.Win32Exception(error);
        }finally{
            if(data!=IntPtr.Zero)Marshal.FreeHGlobal(data);
            if(marker!=IntPtr.Zero)PssWalkMarkerFree(marker);
            PssFreeSnapshot(new IntPtr(-1),snapshot);
        }
        return counts;
    }
    [DllImport("user32.dll",CharSet=CharSet.Unicode)] public static extern IntPtr FindWindowEx(IntPtr p,IntPtr a,string cls,IntPtr t);
    [DllImport("user32.dll")] public static extern IntPtr SendMessage(IntPtr h,int m,int w,int l);
    [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h,int m,int w,int l);
    [DllImport("user32.dll")] public static extern int GetGuiResources(IntPtr h,int kind);
    [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h,out R rect);
    [StructLayout(LayoutKind.Sequential)]public struct R {public int x,y,w,h;}
    public static double[] Measure(IntPtr main,IntPtr view,int frames,bool edit){
        var data=new double[frames];
        GetClientRect(view,out R box);
        for(int i=0;i<frames;i++){
            long start=Stopwatch.GetTimestamp();
            SendMessage(main,273,(i&1)==0?309:308,0);
            if(edit){
                if((i&1)==0){
                    int point=(box.w/2-80)+((box.h/2-60+(i*7)%120)<<16);
                    SendMessage(view,513,1,point);
                    SendMessage(view,512,1,point+160);
                    SendMessage(view,514,0,point+160);
                }else SendMessage(main,273,205,0);
            }
            // Require a complete WM_PAINT for every input, including burst input.
            SendMessage(view,15,0,0);
            data[i]=(Stopwatch.GetTimestamp()-start)*1000.0/Stopwatch.Frequency;
        }
        return data;
    }
}
'@
$src=Join-Path ([IO.Path]::GetTempPath()) ("frames-"+[guid]::NewGuid().ToString('N')+".fw3edit")
try{
    $null=& $cli new 4320 7680 FF445577 $src gradient:linear:FF213549:FFF5A863:0,0,4319,7679
    if($LASTEXITCODE){throw 'Fixture creation failed'}
    $order=if($Only -ne 'Both'){$Only}elseif($Reverse){'Candidate','Baseline'}else{'Baseline','Candidate'}
    foreach($build in $order){
        $path=if($build -eq 'Baseline'){$Baseline}else{$Candidate}
        $proc=Start-Process $path -ArgumentList ('"'+$src+'"') -WindowStyle Hidden -PassThru
        $main=0
        try{
            $deadline=[datetime]::Now.AddSeconds(20)
            do {
                Start-Sleep -Milliseconds 200
                $state=& $ctl attach $proc.Id canvas info 2>$null |ConvertFrom-Json
            }until(($state.width -eq 4320 -and !$state.busy) -or [datetime]::Now -gt $deadline)
            if($state.width -ne 4320){throw 'Fixture not loaded'}
            $main=[IntPtr](& $ctl attach $proc.Id info|ConvertFrom-Json).hwnd
            $view=[FrameTest]::FindWindowEx($main,0,'FW3ImageEdit.Canvas',0)
            $rect=New-Object FrameTest+R
            if(![FrameTest]::GetClientRect($view,[ref]$rect) -or $rect.w -le 0 -or $rect.h -le 0){throw 'Canvas missing'}
            if($Edit){$null=[FrameTest]::SendMessage($main,273,207,0)}
            $warm=[FrameTest]::Measure($main,$view,10,$Edit.IsPresent)
            $proc.Refresh()
            $start=$proc.PrivateMemorySize64
            $gdi=[FrameTest]::GetGuiResources($proc.Handle,0)
            $handles=$proc.HandleCount
            $cpu=$proc.TotalProcessorTime
            $batch=if($TraceResources){1000}else{$Frames}
            $samples=for($startFrame=0;$startFrame -lt $Frames;$startFrame+=$batch){
                [FrameTest]::Measure($main,$view,[math]::Min($batch,$Frames-$startFrame),$Edit.IsPresent)
                if($TraceResources){
                    $proc.Refresh()
                    Write-Information ("At {0} frames: handles {1}, GDI {2}, private {3:n2} MiB" -f
                        [math]::Min($startFrame+$batch,$Frames),$proc.HandleCount,
                        [FrameTest]::GetGuiResources($proc.Handle,0),($proc.PrivateMemorySize64/1MB)) -InformationAction Continue
                }
            }
            $proc.Refresh()
            $sorted=$samples|Sort-Object
            [pscustomobject]@{Build=$build;Frames=$Frames;View="$($rect.w)x$($rect.h)"
                FirstFitMs=[math]::Round($warm[1],3)
                MedianMs=[math]::Round($sorted[[math]::Ceiling($Frames*.5)-1],3)
                P95Ms=[math]::Round($sorted[[math]::Ceiling($Frames*.95)-1],3)
                MaxMs=[math]::Round($sorted[-1],3)
                CpuMs=[math]::Round(($proc.TotalProcessorTime-$cpu).TotalMilliseconds,1)
                PrivateMiB=[math]::Round($proc.PrivateMemorySize64/1MB,1)
                PrivateDeltaMiB=[math]::Round(($proc.PrivateMemorySize64-$start)/1MB,2)
                GdiDelta=[FrameTest]::GetGuiResources($proc.Handle,0)-$gdi;HandleDelta=$proc.HandleCount-$handles}
            if($WakeSeconds){
                Start-Sleep -Milliseconds 800
                [FrameTest]::Activity($main,$WakeSeconds)
            }
            if($IdleSeconds){
                $types=[FrameTest]::Types($proc)
                $proc.Refresh()
                $idleCpu=$proc.TotalProcessorTime
                $t=[Diagnostics.Stopwatch]::StartNew()
                "Initial handles $($proc.HandleCount), typed $(($types.Values|Measure-Object -Sum).Sum)"
                $last=''
                foreach($sec in 1..$IdleSeconds){
                    Start-Sleep -Milliseconds ([math]::Max(0,1000*$sec-$t.ElapsedMilliseconds))
                    $current=[FrameTest]::Types($proc)
                    $proc.Refresh()
                    $delta=foreach($key in (($types.Keys+$current.Keys)|Sort-Object -Unique)){
                        $diff=$current[$key]-$types[$key]
                        if($diff){"$key=$diff"}
                    }
                    $sample="$($proc.HandleCount) handles $($delta -join ' ')"
                    if($last -ne $sample -or $sec -eq $IdleSeconds){"$sec s $sample"}
                    $last=$sample
                }
                "Idle CPU ms $(($proc.TotalProcessorTime-$idleCpu).TotalMilliseconds)"
            }
            if($TraceResources){
                Start-Sleep -Seconds 3
                $proc.Refresh()
                "After idle: handles $($proc.HandleCount) (start $handles), GDI $([FrameTest]::GetGuiResources($proc.Handle,0)) (start $gdi)"
            }
            if($Edit){
                $state=& $ctl attach $proc.Id canvas info|ConvertFrom-Json
                if($state.dirty -or $state.revision){throw 'Undo did not restore original revision'}
                $null=[FrameTest]::SendMessage($main,273,206,0)
                $state=& $ctl attach $proc.Id canvas info|ConvertFrom-Json
                $null=[FrameTest]::SendMessage($main,273,205,0)
                if($state.revision -ne ($Frames+10)/2){throw "Lost strokes: $state"}
            }
        } finally {
            if($main){$null=[FrameTest]::PostMessage($main,16,0,0)}
            if(!$proc.WaitForExit(5000)){throw "Close failed for test PID $($proc.Id)"}
            $proc.Dispose()
        }
    }
} finally {Remove-Item -LiteralPath $src -ErrorAction SilentlyContinue}
