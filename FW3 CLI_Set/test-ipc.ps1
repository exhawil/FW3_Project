# Runs only against the two editor processes created by this test.
$ErrorActionPreference='Stop'
$ctl=(Resolve-Path "$PSScriptRoot/build/release/Release/fw3-control.exe").Path
$cli=(Resolve-Path "$PSScriptRoot/../FW3 ImageEdit/build/Release/fw3imgedit.exe").Path
$gui=(Resolve-Path "$PSScriptRoot/../FW3 ImageEdit/build/Release/FW3ImageEdit.exe").Path
$root=New-Item -ItemType Directory -Path (Join-Path "$PSScriptRoot/build" ('ipc-'+[guid]::NewGuid().ToString('N')))
Add-Type 'using System;using System.Runtime.InteropServices;public static class Fw3IpcTest { [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h,int m,int w,int l); }'
function Invoke-Editor([int]$processId,[string[]]$command) {
    $out=& $ctl attach $processId @command
    if($LASTEXITCODE){throw "IPC failed for $processId $command"}
    $out|ConvertFrom-Json
}
function Assert-Pixel([string]$file,[string]$color) {
    if((& $cli sample $file 180 50|ConvertFrom-Json).argb -ne $color){throw "Unexpected color in $file"}
}
$apps=@()
try {
    foreach($i in 1,2) {
        $src=Join-Path $root "source $i.png"
        $null=& $cli new 320 220 FFFFFF $src
        if($LASTEXITCODE){throw 'Fixture creation failed'}
        $apps+=Start-Process $gui -ArgumentList ('"'+$src+'"') -PassThru -WindowStyle Hidden
    }
    $deadline=(Get-Date).AddSeconds(10)
    do {
        Start-Sleep -Milliseconds 100
        $sessions=@((& $ctl sessions|ConvertFrom-Json)|Where-Object pid -in $apps.Id)
    } until ($sessions.Count -eq 2 -or (Get-Date) -ge $deadline)
    if($sessions.Count -ne 2){throw 'Missing IPC windows'}
    $one=$apps[0].Id
    $two=$apps[1].Id
    $w=(Invoke-Editor $one windows).hwnd
    $filtered=@((& $ctl sessions --app imageedit | ConvertFrom-Json))
    if ($LASTEXITCODE -or @($filtered | Where-Object pid -in $apps.Id).Count -ne 2 -or
        @($filtered | Where-Object { $_.app -and $_.app -ne 'FW3ImageEdit.exe' }).Count) { throw 'Bad app filter' }
    $byApp=& $ctl attach --app imageedit --hwnd $w status | ConvertFrom-Json
    if ($LASTEXITCODE -or $byApp.pid -ne $one -or $byApp.hwnd -ne $w) { throw 'App selector picked the wrong window' }
    & $ctl attach --app imageedit status 2>$null
    if (!$LASTEXITCODE) { throw 'Accepted ambiguous app' }
    & $ctl attach --app imageview --hwnd $w status 2>$null
    if (!$LASTEXITCODE) { throw 'Accepted a different app' }
    & $ctl sessions --app unknown 2>$null
    if (!$LASTEXITCODE) { throw 'Accepted unknown app' }
    if(!(Invoke-Editor $one capabilities).commands.Contains('brush')){throw 'Missing brush capability'}
    $deadline=(Get-Date).AddSeconds(10)
    do {
        Start-Sleep -Milliseconds 80
        $a=Invoke-Editor $one @('canvas','info')
        $b=Invoke-Editor $two @('canvas','info')
    } until ((!$a.busy -and !$b.busy -and $a.width -eq 320 -and $b.height -eq 220) -or (Get-Date) -ge $deadline)
    $events=Join-Path $root 'events.jsonl'
    $watch=Start-Process $ctl -ArgumentList "attach $one subscribe" -WindowStyle Hidden -RedirectStandardOutput $events -PassThru
    Start-Sleep -Milliseconds 350
    $null=Invoke-Editor $one @('--hwnd',"$w",'brush','stroke:21,100,100,smooth:167B72:20,50;270,50')
    $null=Invoke-Editor $one @('canvas','snapshot',"$root/after.png")
    Assert-Pixel "$root/after.png" 'FF167B72'
    $null=Invoke-Editor $two @('canvas','snapshot',"$root/other.png")
    Assert-Pixel "$root/other.png" 'FFFFFFFF'
    foreach($command in @('unknown','brush fill:123456','brush stroke:10000:ABABAB:1,1')) {
        & $ctl attach $one $command 2>$null
        if(!$LASTEXITCODE){throw "Unexpectedly accepted $command"}
    }
    & $ctl attach $two --hwnd $w status 2>$null
    if(!$LASTEXITCODE){throw 'Accepted wrong window'}
    & $ctl attach $two canvas snapshot "$root/after.png" 2>$null
    if(!$LASTEXITCODE){throw 'Overwrote existing output'}
    Assert-Pixel "$root/after.png" 'FF167B72'
    foreach($action in 'undo','redo','undo') {
        $null=Invoke-Editor $one $action
        $file=Join-Path $root "$action-$([guid]::NewGuid()).png"
        $null=Invoke-Editor $one @('canvas','snapshot',$file)
        Assert-Pixel $file $(if($action -eq 'undo'){'FFFFFFFF'}else{'FF167B72'})
    }
    if((Invoke-Editor $one @('canvas','info')).dirty){throw 'Unexpected dirty state'}
    $timing=Measure-Command {foreach($i in 1..30){$null=Invoke-Editor $one status}}
    "30 status calls including process startup: $([int]$timing.TotalMilliseconds) ms"
} finally {
    foreach($app in $apps) {
        if($app.HasExited){continue}
        $target=Invoke-Editor $app.Id info
        if(!$target.visible -and $target.title -like 'source *.png *' -and !($target.title.Contains('*'))) {
            $null=[Fw3IpcTest]::PostMessage([IntPtr]$target.hwnd,16,0,0)
            if(!$app.WaitForExit(5000)){throw 'Editor did not exit'}
        }
    }
}
if(!$watch.WaitForExit(3000) -or !(Select-String '"event":"closed"' $events)){throw 'Missing closed event'}
if(!(Select-String '"event":"value"' $events)){throw 'Missing canvas change event'}
if((& $ctl sessions|ConvertFrom-Json)|Where-Object pid -in $apps.Id){throw 'Stale session'}
'IPC integration passed'
