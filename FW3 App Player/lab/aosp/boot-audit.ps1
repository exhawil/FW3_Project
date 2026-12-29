param([Parameter(Mandatory)][string]$Image,[int]$Runs=1,[switch]$KernelLog)
$ErrorActionPreference='Stop'
$root=Join-Path ([Environment]::GetFolderPath('MyDocuments')) 'FW3 Data\FW3 App Player'
$sdk="$root\sdk"
if($Image -notmatch '^fw3-[0-9A-F]{12}$' -or !(Test-Path "$sdk\system-images\android-35\$Image\x86_64\system.img")){throw 'Stage image first'}
$adb="$sdk\platform-tools\adb.exe"
$env:ANDROID_HOME=$env:ANDROID_SDK_ROOT=$sdk
$env:ANDROID_USER_HOME=$env:ANDROID_EMULATOR_HOME="$root\.android"
$env:ANDROID_SDK_HOME=$root
$env:ANDROID_ADB_SERVER_PORT='5047'
$env:HOME=$env:USERPROFILE=$root
$env:TEMP=$env:TMP="$root\temp"
$log="$root\Lab\boot-audit\$Image"
$env:ANDROID_AVD_HOME="$log\avd"
$avd="$log\avd\FW3Audit.avd"
$target=@('-P','5047','-s','emulator-5580')
if((& $adb -P 5047 devices) -match 'emulator-5580'){throw 'Audit port occupied'}
New-Item -ItemType Directory -Force $avd|Out-Null
"avd.ini.encoding=UTF-8","path=$avd","target=android-35"|Set-Content "$log\avd\FW3Audit.ini" -Encoding utf8NoBOM
$config=Get-Content "$root\avd\FW3Lab.avd\config.ini" -Raw
$config=$config.Replace('FW3Lab','FW3Audit') -replace '(?m)^image.sysdir.1[^\r\n]*',"image.sysdir.1 = system-images/android-35/$Image/x86_64/"
[IO.File]::WriteAllText("$avd\config.ini",$config)
function Invoke-AuditShell([string]$Command){& $adb @target shell $Command 2>$null}
for($i=0;$i -le $Runs;$i++){
    $prefix="$log\boot-$i"
    $t=[Diagnostics.Stopwatch]::StartNew()
    $p=Start-Process "$sdk\emulator\emulator.exe" -WindowStyle Hidden -ArgumentList ('-avd FW3Audit -port 5580 -gpu host -accel on -no-boot-anim -no-metrics -qt-hide-window -no-snapshot -feature -QuickbootFileBacked'+$(if($KernelLog){' -show-kernel'}else{''})) -PassThru -RedirectStandardOutput "$prefix.log" -RedirectStandardError "$prefix.err"
    $ours=$false
    try{
        do{
            if($p.HasExited -or $t.Elapsed.TotalSeconds -gt 90){throw "Audit startup failed. See $prefix.log"}
            Start-Sleep -Milliseconds 150
            if(!$ours){$ours=((& $adb @target emu avd name 2>$null|Select-Object -First 1) -eq 'FW3Audit')}
        }until($ours -and (Invoke-AuditShell 'getprop sys.boot_completed') -eq '1')
        "run $i boot_completed=$($t.ElapsedMilliseconds) ms"
        if($i -eq 0){
            $builtin=(Invoke-AuditShell 'pm path com.fw3.home') -match '^package:/product/'
            if(!$builtin){
                & $adb @target install -r --no-incremental "$PSScriptRoot\..\..\..\FW3HomeLauncher-Android.apk"
                if($LASTEXITCODE){throw 'FW3 Home installation failed'}
                Invoke-AuditShell 'cmd package set-home-activity --user 0 com.fw3.home/android.app.NativeActivity'
            }else{
                Invoke-AuditShell 'getprop ro.product.locale;getprop ro.localization.locale_filter;pm path com.fw3.home;cmd package resolve-activity --brief -a android.intent.action.MAIN -c android.intent.category.HOME'
            }
            Invoke-AuditShell 'settings put global window_animation_scale 0; settings put global transition_animation_scale 0; settings put global animator_duration_scale 0; input keyevent HOME'
            Start-Sleep -Seconds 4
            Invoke-AuditShell 'settings put secure immersive_mode_confirmations confirmed;input keyevent HOME; sleep 1;dumpsys window|grep mCurrentFocus'
        }else{
            Start-Sleep -Seconds 8
            Invoke-AuditShell 'dumpsys window|grep mCurrentFocus;wm size;pm list features|grep uwb;getprop ro.build.host;dumpsys SurfaceFlinger |grep GLES:|head -1'
            $events=Invoke-AuditShell 'logcat -d -b system -b events -b main -b crash -v monotonic'
            $events|Set-Content "$prefix.events"
            $events|Select-String 'Displayed com.fw3|boot_progress_start:|boot_progress_enable_screen:|UwbServiceCore: Error|dumpstate: startBugreport|Fatal signal'|ForEach-Object Line|Select-Object -First 10
            if($builtin){
                Invoke-AuditShell 'pm list packages | grep -E "launcher|devicediagnostics|dynsystem|webview";cmd activity get-config|head -1;am start -W -n com.fw3.home/.Picker | head -4; sleep 0.5; dumpsys window|grep mCurrentFocus; input keyevent ESCAPE; sleep 0.4; dumpsys window|grep mCurrentFocus'
                Invoke-AuditShell 'am start -W -a android.settings.SETTINGS |head -4;sleep 0.8; input mouse scroll 600 950 --axis VSCROLL,-1; dumpsys window|grep mCurrentFocus; input keyevent HOME;sleep 0.4;dumpsys window|grep mCurrentFocus'
            }
        }
    }finally{
        if($ours){& $adb @target emu kill; if(!$p.WaitForExit(30000)){throw 'Audit emulator still running'}}
    }
}
