param([string]$Executable="$PSScriptRoot/../build/Release/fw3imgedit.exe")
$ErrorActionPreference='Stop'
$cli=(Resolve-Path $Executable).Path
$root=New-Item -ItemType Directory -Path (Join-Path ([IO.Path]::GetTempPath()) ('fw3-large-'+[guid]::NewGuid().ToString('N')))
$in=New-Item -ItemType Directory -Path "$root/input"
$out=New-Item -ItemType Directory -Path "$root/output"
$src=Join-Path $in 'first.fw3edit'
$restored=Join-Path $root 'recovered.fw3edit'
function Run([string[]]$argv){
    $data=& $cli @argv
    if($LASTEXITCODE){throw "Failed $argv"}
    $data|ConvertFrom-Json
}
# Only the newly created process group can receive this test's console break.
Add-Type @'
using System;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;
public static class BatchCancel {
    [StructLayout(LayoutKind.Sequential)] struct Startup {
        public int size; public IntPtr reserved,desktop,title;
        public int x,y,w,h,cols,rows,fill,flags;
        public short show,bytes; public IntPtr extra,input,output,error;
    }
    [StructLayout(LayoutKind.Sequential)] struct Child {public IntPtr process,thread;public uint pid,tid;}
    [DllImport("kernel32.dll",CharSet=CharSet.Unicode, SetLastError=true)]
    static extern bool CreateProcess(string app,StringBuilder args,IntPtr pa,IntPtr ta,bool inherit,uint flags,IntPtr env,string cwd,ref Startup info,out Child child);
    [DllImport("kernel32.dll")] static extern bool GenerateConsoleCtrlEvent(uint evt,uint group);
    [DllImport("kernel32.dll")] static extern uint WaitForSingleObject(IntPtr handle,uint ms);
    [DllImport("kernel32.dll")] static extern bool GetExitCodeProcess(IntPtr handle,out uint code);
    [DllImport("kernel32.dll")] static extern bool CloseHandle(IntPtr h);
    [DllImport("kernel32.dll")] static extern bool TerminateProcess(IntPtr h,uint code);
    public static double Run(string exe,string root,string format){
        Startup info=new Startup();info.size=Marshal.SizeOf(info);
        Child c;
        string options=format.Length==0?"":" --format "+format;
        if(!CreateProcess(exe,new StringBuilder("fw3imgedit batch input output empty.txt"+options),IntPtr.Zero,IntPtr.Zero,false,0x200,IntPtr.Zero,root,ref info,out c))
            throw new System.ComponentModel.Win32Exception();
        try {
            if(c.pid==0)throw new Exception("Missing process group");
            var watch=System.Diagnostics.Stopwatch.StartNew();
            var folder=Path.Combine(root,"output");
            while(true){
                if(format.Length==0){
                    if(File.Exists(Path.Combine(folder,"first.fw3edit.png")))break;
                }else if(Directory.GetFiles(folder,".fw3-save-*.tmp").Length!=0){
                    // Ensure the writer is active before requesting cancellation.
                    if(WaitForSingleObject(c.process,20)==0)throw new Exception("Writer already exited");
                    break;
                }
                if(WaitForSingleObject(c.process,2)==0||watch.ElapsedMilliseconds>30000)throw new Exception("First output missing");
            }
            watch.Restart();
            if(!GenerateConsoleCtrlEvent(1,c.pid))throw new Exception("A Windows console is required for this test");
            uint code;
            if(WaitForSingleObject(c.process,30000)!=0||!GetExitCodeProcess(c.process,out code)||code!=130)
                throw new Exception("Expected graceful cancellation with exit code 130");
            return watch.Elapsed.TotalMilliseconds;
        } finally {
            if(WaitForSingleObject(c.process,0)!=0){TerminateProcess(c.process,1);WaitForSingleObject(c.process,5000);}
            CloseHandle(c.thread);CloseHandle(c.process);
        }
    }
}
'@
try {
    $null=Run @('new',4320,7680,'FF14536D',$src,'gradient:linear:FF213549:FFF5A863:0,0,4319,7679',
        'layer-add:Wash','fill:80505152','select-ellipse:replace:240,800,3800,6100','select-save:Oval',
        'mask-from-selection:48','select-clear','vector-add:shape:rect-fill:pixel:1:FF4488CC:2050,3780,2280,3920')
    $hash=(Get-FileHash $src).Hash
    $lock=[IO.File]::Open($src,'Open','Read','Read')
    try {
        & $cli edit $src $src flip-x 2>$null |Out-Null
        if(!$LASTEXITCODE){throw 'Expected a replacement failure'}
    } finally {$lock.Dispose()}
    if((Get-FileHash $src).Hash -ne $hash -or @(Get-ChildItem $in -Force).Count -ne 1){throw 'Failed save damaged original or left temporary files'}
    $null=Run @('recover',$in.FullName,$restored)
    if((Get-FileHash $restored).Hash -ne $hash){throw 'Recovery project bytes changed'}
    $doc=Run @('layers',$restored)
    if($doc.layers.Count -ne 3 -or !$doc.layers[1].mask -or !$doc.layers[2].object -or
        (Run @('selections',$restored)).selections[0] -ne 'Oval'){throw 'Recovery lost document data'}
    foreach($n in 2..5){Copy-Item -LiteralPath $src -Destination "$in/next$n.fw3edit"}
    [IO.File]::WriteAllText("$root/empty.txt",'')
    foreach($format in 'png','fw3edit'){
        $elapsed=[BatchCancel]::Run($cli,$root.FullName,$format)
        if(@(Get-ChildItem $out -Force).Count){throw "Cancelled $format write published a file or left temporary data"}
        if((Get-FileHash $src).Hash -ne $hash){throw 'Batch changed source bytes'}
        "$format writer cancelled, process exited in $elapsed ms"
    }
    $null=[BatchCancel]::Run($cli,$root.FullName,'')
    $files=@(Get-ChildItem $out -File -Force)
    if(!$files.Count -or $files.Count -ge 5){throw 'Batch did not stop'}
    foreach($file in $files){
        $image=Run @('info',$file.FullName)
        if($image.width -ne 4320 -or $image.height -ne 7680 -or !$file.Length -or
            (Run @('sample',$file.FullName,2160,3840)).argb -ne 'FF4488CC'){throw 'Invalid or partial output'}
    }
    "8K save failure, recovery, layers, mask, vector, selection and batch cancellation passed ($($files.Count) finished)"
} finally {
    foreach($folder in $in,$out,$root){
        foreach($item in Get-ChildItem -LiteralPath $folder -File -Force){Remove-Item -LiteralPath $item.FullName}
        Remove-Item -LiteralPath $folder.FullName
    }
}
