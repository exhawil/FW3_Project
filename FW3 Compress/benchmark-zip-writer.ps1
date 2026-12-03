param(
    [Parameter(Mandatory)][string]$Baseline,
    [Parameter(Mandatory)][string]$Candidate,
    [Parameter(Mandatory)][string]$WorkDir,
    [int]$Runs=5,
    [string]$Report
)
$ErrorActionPreference='Stop'
if($Runs -lt 1){throw 'At least one measured run is required'}
$Baseline=(Resolve-Path $Baseline).Path
$Candidate=(Resolve-Path $Candidate).Path
$root=(New-Item -ItemType Directory -Path $WorkDir -ErrorAction Stop).FullName
Add-Type -AssemblyName System.IO.Compression.FileSystem
Add-Type @"
using System;
using System.Diagnostics;
using System.Runtime.InteropServices;
public static class Fw3Measure {
    [StructLayout(LayoutKind.Sequential)]
    struct Counters {
        public uint cb,faults;
        public UIntPtr peakWorkingSet,workingSet,peakPaged,paged,peakNonPaged,nonPaged,pagefile,peakPagefile;
    }
    [DllImport("psapi",SetLastError=true)]
    static extern bool GetProcessMemoryInfo(IntPtr p,ref Counters c,uint size);
    public static double[] Run(string exe,string args) {
        var info=new ProcessStartInfo(exe,args){UseShellExecute=false,CreateNoWindow=true,RedirectStandardOutput=true};
        var timer=Stopwatch.StartNew();
        using(var p=Process.Start(info)) {
            var handle=p.Handle;
            p.StandardOutput.ReadToEnd();
            p.WaitForExit();timer.Stop();
            if(p.ExitCode!=0)throw new Exception("Compression failed: "+p.ExitCode);
            var c=new Counters();c.cb=(uint)Marshal.SizeOf(typeof(Counters));
            if(!GetProcessMemoryInfo(handle,ref c,c.cb))throw new System.ComponentModel.Win32Exception();
            return new double[]{timer.Elapsed.TotalMilliseconds,c.peakWorkingSet.ToUInt64()/1048576.0};
        }
    }
}
"@
$rng=[Random]::new(527)
$data=[byte[]]::new(1MB)
$log=[byte[]]::new(1MB)
$line=[Text.Encoding]::UTF8.GetBytes("2026-11-28T09:32:18Z api GET /assets/fonts/regular.woff2 response=200 bytes=87112 cache=hit worker=07`r`n")
for($i=0;$i -lt $log.Length;$i+=$line.Length){[Array]::Copy($line,0,$log,$i,[Math]::Min($line.Length,$log.Length-$i))}
function Write-Sample($path,$blocks,$kind) {
    $f=[IO.File]::Create($path)
    try { for($i=0;$i -lt $blocks;$i++) {
        if($kind -eq 'random' -or ($kind -eq 'mixed' -and ($i%8 -lt 4))){
            $rng.NextBytes($data);$f.Write($data,0,$data.Length)
        } else {
            for($j=0;$j -lt $log.Length;$j+=256){$log[$j]=[byte]$rng.Next(32,127)}
            $f.Write($log,0,$log.Length)
        }
    }}finally{$f.Dispose()}
}
$sets=@('large-log','large-mixed','duplicates','distinct-files','random','small-files')
foreach($set in $sets){$null=New-Item -ItemType Directory "$root/$set"}
Write-Sample "$root/large-log/data.bin" 320 log
Write-Sample "$root/large-mixed/data.bin" 320 mixed
Write-Sample "$root/random/data.bin" 64 random
foreach($i in 1..8){Write-Sample "$root/distinct-files/file$i.bin" 40 log}
Write-Sample "$root/duplicates/copy0.bin" 12 log
foreach($i in 1..7){Copy-Item "$root/duplicates/copy0.bin" "$root/duplicates/copy$i.bin"}
foreach($i in 1..1200){$tiny=[byte[]]::new(1024);$rng.NextBytes($tiny);[IO.File]::WriteAllBytes("$root/small-files/$i.bin",$tiny)}
$details=@()
foreach($set in $sets) {
    $expected=@{}
    $inputBytes=0L
    foreach($f in Get-ChildItem "$root/$set" -File){$expected["$set/$($f.Name)"]=(Get-FileHash $f.FullName).Hash;$inputBytes+=$f.Length}
    for($i=0;$i -le $Runs;$i++){
        $order=if($i%2){'candidate','baseline'}else{'baseline','candidate'}
        foreach($version in $order) {
            $exe=if($version -eq 'baseline'){$Baseline}else{$Candidate}
            $zip="$root/$set-$version.zip"
            $values=[Fw3Measure]::Run($exe,('compress "{0}" --output "{1}"' -f "$root/$set",$zip))
            $bytes=(Get-Item $zip).Length
            if($i -eq $Runs){
                $archive=[IO.Compression.ZipFile]::OpenRead($zip)
                try{
                    $seen=@{}
                    foreach($entry in $archive.Entries){
                        if(!$entry.Name){continue}
                        $stream=$entry.Open()
                        try{$hash=(Get-FileHash -InputStream $stream -Algorithm SHA256).Hash}finally{$stream.Dispose()}
                        if($seen.ContainsKey($entry.FullName) -or $expected[$entry.FullName] -ne $hash){throw "Bad ZIP entry: $($entry.FullName)"}
                        $seen[$entry.FullName]=$true
                    }
                    if($seen.Count -ne $expected.Count){throw 'Missing ZIP entries'}
                }finally{$archive.Dispose()}
            } else {Remove-Item -LiteralPath $zip}
            if($i){$details+=[pscustomobject]@{dataset=$set;version=$version;run=$i;operation="compress";ms=$values[0];peakMiB=$values[1];inputBytes=$inputBytes;zipBytes=$bytes}}
        }
    }
    $unpacked=(New-Item -ItemType Directory "$root/unpacked-$set").FullName
    for($i=0;$i -le $Runs;$i++){
        $order=if($i%2){'candidate','baseline'}else{'baseline','candidate'}
        foreach($version in $order){
            $exe=if($version -eq 'baseline'){$Baseline}else{$Candidate}
            $zip="$root/$set-$version.zip"
            $values=[Fw3Measure]::Run($exe,('extract "{0}" --output "{1}"' -f $zip,$unpacked))
            if($i){$details+=[pscustomobject]@{dataset=$set;version=$version;run=$i;operation="extract";ms=$values[0];peakMiB=$values[1];inputBytes=$inputBytes;zipBytes=(Get-Item $zip).Length}}
            foreach($name in $expected.Keys){
                $file=Join-Path $unpacked $name
                if($i -eq $Runs -and (Get-FileHash -LiteralPath $file).Hash -ne $expected[$name]){throw "Extraction mismatch: $file"}
                Remove-Item -LiteralPath $file
            }
            [IO.Directory]::Delete((Join-Path $unpacked $set))
        }
    }
    Write-Host "Verified $set"
}
if($Report){$details | ConvertTo-Json | Set-Content -LiteralPath $Report -Encoding utf8}
$details
