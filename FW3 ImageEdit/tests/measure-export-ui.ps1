param([switch]$Baseline,[ValidateRange(3,200)][int]$Runs=9,[switch]$Small,[switch]$Recovery)
$ErrorActionPreference='Stop'
$dir=New-Item -ItemType Directory -Path "$PSScriptRoot/../build/export-ui-$([guid]::NewGuid().ToString('N'))"
$ctl=(Resolve-Path "$PSScriptRoot/../../FW3 CLI_Set/build/release/Release/fw3-control.exe").Path
$bin=if($Baseline){'pre-small'}else{'Release'}
$gui=(Resolve-Path "$PSScriptRoot/../build/$bin/FW3ImageEdit.exe").Path
$cli=(Resolve-Path "$PSScriptRoot/../build/$bin/fw3imgedit.exe").Path
Add-Type -AssemblyName UIAutomationClient,UIAutomationTypes
Add-Type @'
using System;
using System.Runtime.InteropServices;
public static class ExportTest {
    [DllImport("user32.dll",CharSet=CharSet.Unicode)]public static extern IntPtr FindWindowEx(IntPtr parent,IntPtr after,string cls,IntPtr title);
    [DllImport("user32.dll")]public static extern IntPtr GetLastActivePopup(IntPtr h);
    [DllImport("user32.dll")]public static extern IntPtr GetDlgItem(IntPtr h,int id);
    [DllImport("user32.dll")]public static extern bool PostMessage(IntPtr h,int msg,int w,int l);
    [DllImport("user32.dll")]public static extern IntPtr SendMessage(IntPtr h,int msg,int w,int l);
    [DllImport("user32.dll",CharSet=CharSet.Unicode)]public static extern IntPtr SendMessage(IntPtr h,int msg,int w,string value);
    [DllImport("user32.dll",CharSet=CharSet.Unicode)]static extern int SendMessage(IntPtr h,int msg,int n,System.Text.StringBuilder s);
    public static string Text(IntPtr h){
        var buf=new System.Text.StringBuilder(256);
        SendMessage(h,13,256,buf);
        return buf.ToString();
    }
}
'@
function Set-Number([int]$id,[int]$value){
    if(![ExportTest]::SendMessage([ExportTest]::GetDlgItem($dlg,$id),12,0,"$value")){throw "Missing field $id"}
    $null=[ExportTest]::SendMessage($dlg,273,(0x3000000+$id),0)
}
function Set-Format([int]$index){
    $null=[ExportTest]::SendMessage([ExportTest]::GetDlgItem($dlg,1503),334,$index,0)
    $null=[ExportTest]::SendMessage($dlg,273,(65536+1503),0)
}
function Wait-Status([string]$pattern) {
    $timer=[Diagnostics.Stopwatch]::StartNew()
    do {
        $label=[ExportTest]::GetDlgItem($dlg,1501)
        if($label -eq [IntPtr]::Zero){throw 'Status control gone'}
        $status=[ExportTest]::Text($label)
        if($status -match $pattern){return $status}
        if($timer.ElapsedMilliseconds -gt 6000){throw "Timed out waiting for $pattern, status $status"}
        [Threading.Thread]::Sleep(1)
    }while($true)
}
try {
    $path="$dir/input.fw3edit"
    if($Small){
        $null=& $cli new 120 80 00000000 $path gradient:linear:80AABBCC:FF129384:0,0,119,79
    }else{
        $null=& $cli new 1920 1080 00000000 $path gradient:linear:80AABBCC:FF129384:0,0,1919,1079
    }
    if($LASTEXITCODE){throw 'Fixture failed'}
    $null=& $cli export $path "$dir/test.jpg" 1920x1080 --jpeg-quality 89
    if($LASTEXITCODE){throw 'Reference export failed'}
    $bytes=(Get-Item "$dir/test.jpg").Length
    $proc=Start-Process $gui -WindowStyle Hidden -ArgumentList ('"'+$path+'"') -PassThru
    Start-Sleep -Milliseconds 1200
    $main=[IntPtr](& $ctl attach $proc.Id info|ConvertFrom-Json).hwnd
    if($Recovery){
        $folder=Join-Path ([Environment]::GetFolderPath('MyDocuments')) 'FW3 Data/FW3 ImageEdit/복구'
        $null=[IO.Directory]::CreateDirectory($folder)
        if(Get-ChildItem -LiteralPath $folder -Filter '*.fw3edit'){throw 'Recovery folder already in use'}
        $tag=[guid]::NewGuid().ToString('B')
        $large=Join-Path $folder "0-A $tag.fw3edit"
        $smallPath=Join-Path $folder "0-B $tag.fw3edit"
        $null=& $cli new 4320 7680 FF14536D $large gradient:linear:FF213549:FFF5A863:0,0,4319,7679 layer-add:Wash fill:80505152
        if($LASTEXITCODE){throw 'Large recovery fixture failed'}
        $null=& $cli new 97 61 FF14536D $smallPath
        if($LASTEXITCODE){throw 'Small recovery fixture failed'}
        $canvas=[ExportTest]::FindWindowEx($main,0,'FW3ImageEdit.Canvas',0)
        $null=& $ctl attach $proc.Id canvas snapshot "$dir/before.png"
        if($LASTEXITCODE){throw 'Snapshot before restore failed'}
        $before=& $ctl attach $proc.Id canvas info|ConvertFrom-Json
        $null=[ExportTest]::PostMessage($main,273,863,0)
        $timer=[Diagnostics.Stopwatch]::StartNew()
        do{
            Start-Sleep -Milliseconds 10
            $dlg=[ExportTest]::GetLastActivePopup($main)
            $list=[ExportTest]::GetDlgItem($dlg,1506)
            if($timer.ElapsedMilliseconds -gt 5000){throw 'Missing recovery list'}
        }until($list -and [ExportTest]::SendMessage($list,395,0,0) -eq 2)
        $view=[ExportTest]::GetDlgItem($dlg,1500)
        foreach($index in 1,0,1,0,1){
            Start-Sleep -Milliseconds 60
            $null=[ExportTest]::SendMessage($list,390,$index,0)
            $null=[ExportTest]::SendMessage($dlg,273,(65536+1506),$list.ToInt32())
        }
        $timer.Restart()
        while([ExportTest]::Text($view) -notmatch '97 × 61'){
            if($timer.ElapsedMilliseconds -gt 5000){throw "Unexpected preview $([ExportTest]::Text($view))"}
            Start-Sleep -Milliseconds 5
        }
        "Last preview in $($timer.ElapsedMilliseconds) ms"
        Start-Sleep -Milliseconds 700
        $name=[Windows.Automation.AutomationElement]::FromHandle($view).Current.Name
        if($name -notmatch '97 × 61'){throw "Stale accessible preview $name"}
        "Recovery selection passed $name"
        $backupHash=(Get-FileHash $large).Hash
        $null=[ExportTest]::SendMessage($list,390,0,0)
        $null=[ExportTest]::SendMessage($dlg,273,1,0)
        $dlg=[IntPtr]::Zero
        $timer.Restart()
        while([ExportTest]::Text($canvas) -notmatch 'Esc 취소'){
            if($timer.ElapsedMilliseconds -gt 4000){throw "Missing recovery open status $([ExportTest]::Text($canvas))"}
            Start-Sleep -Milliseconds 2
        }
        Start-Sleep -Milliseconds 20
        $timer.Restart()
        $null=[ExportTest]::PostMessage($canvas,256,27,1)
        while([ExportTest]::Text($canvas) -notmatch '열기 취소됨'){
            if($timer.ElapsedMilliseconds -gt 4000){throw 'Recovery cancellation failed'}
            Start-Sleep -Milliseconds 1
        }
        $ms=$timer.Elapsed.TotalMilliseconds
        $after=& $ctl attach $proc.Id canvas info|ConvertFrom-Json
        $null=& $ctl attach $proc.Id canvas snapshot "$dir/after.png"
        if($LASTEXITCODE -or !$before -or !$after -or ($before|ConvertTo-Json) -ne ($after|ConvertTo-Json) -or
           (Get-FileHash "$dir/before.png").Hash -ne (Get-FileHash "$dir/after.png").Hash -or
           (Get-FileHash $large).Hash -ne $backupHash){throw 'Cancelled restore changed canvas, tabs or backup'}
        "Restore cancelled in $ms ms, canvas and backup intact"
        return
    }
    if($Small){
        $null=& $ctl attach $proc.Id canvas snapshot "$dir/original.png"
        if($LASTEXITCODE){throw 'Source snapshot failed'}
    }
    $null=[ExportTest]::PostMessage($main,273,1384,0)
    $until=[datetime]::Now.AddSeconds(6)
    do {
        Start-Sleep -Milliseconds 20
        $dlg=[ExportTest]::GetLastActivePopup($main)
        $label=[ExportTest]::GetDlgItem($dlg,1501)
        if([datetime]::Now -gt $until){throw 'Missing export dialog'}
    }until($dlg -ne $main -and $label -ne [IntPtr]::Zero)
    Start-Sleep -Milliseconds 350
    $label=[ExportTest]::GetDlgItem($dlg,1501)
    Set-Format 0
    Set-Number 1002 1080
    $samples=@()
    foreach($i in 0..$Runs){
        $sw=[Diagnostics.Stopwatch]::StartNew()
        Set-Number 1001 (1920+$i%2)
        if([ExportTest]::Text($label) -notmatch '준비 중'){throw "Missing pending transition $i label=$label dlg=$dlg status=$([ExportTest]::Text($label))"}
        $null=Wait-Status '^$'
        if($i){$samples+=$sw.Elapsed.TotalMilliseconds}
    }
    $sorted=$samples|Sort-Object
    "Baseline=$Baseline N=$Runs median $($sorted[[int][math]::Floor(($Runs-1)/2)]) ms p95 $($sorted[[int][math]::Ceiling(.95*$Runs)-1]) ms"
    Set-Number 1001 1920
    Set-Format 1
    foreach($q in 40,50,60,70,80,89){Set-Number 1502 $q;Start-Sleep -Milliseconds 37}
    $status=Wait-Status '바이트'
    if($status -ne "$bytes 바이트"){throw "Expected $bytes got $status"}
    if(!$Baseline){
        $view=[ExportTest]::GetDlgItem($dlg,1500)
        $name=[Windows.Automation.AutomationElement]::FromHandle($view).Current.Name
        if($name -notmatch "320 × 180 픽셀.*$bytes 바이트"){throw "Preview UIA name $name"}
        "UIA $name"
    }
    Set-Number 1001 16385
    $null=Wait-Status '확인하세요'
    Set-Number 1001 1920
    $null=Wait-Status "^$bytes 바이트$"
    'Latest quality, invalid input and recovery matched.'
    if($Small){
        Set-Format 0
        Set-Number 1001 120
        Set-Number 1002 80
        $null=Wait-Status '^$'
        Set-Number 1001 6400
        Set-Number 1002 4800
        Set-Format 1
        Start-Sleep -Milliseconds 65
        $null=[ExportTest]::SendMessage($dlg,273,2,0)
        $dlg=[IntPtr]::Zero
        Start-Sleep -Milliseconds 200
        $null=& $ctl attach $proc.Id canvas snapshot "$dir/after.png"
        if($LASTEXITCODE -or (Get-FileHash "$dir/after.png").Hash -ne (Get-FileHash "$dir/original.png").Hash){
            throw 'Preview or cancellation changed the source'
        }
        'Shared pixels intact after checkerboard and in-flight close.'
    }
}finally{
    if($dlg -and $dlg -ne [IntPtr]::Zero -and $dlg -ne $main){$null=[ExportTest]::SendMessage($dlg,273,2,0)}
    if($main){$null=[ExportTest]::PostMessage($main,16,0,0)}
    if($proc -and !$proc.WaitForExit(3000)){$proc.Kill();$proc.WaitForExit()}
    if($Recovery -and $large -and $smallPath){Remove-Item -LiteralPath $large,$smallPath -ErrorAction SilentlyContinue}
    Remove-Item -LiteralPath $dir.FullName -Recurse -Force
}
