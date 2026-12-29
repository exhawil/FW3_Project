param([string]$Output = $env:TEMP, [switch]$TestSwitch, [switch]$TestLayout, [switch]$TestRecovery, [switch]$TestKeyboard)
$ErrorActionPreference = 'Stop'

Add-Type -AssemblyName System.Drawing
Add-Type @'
using System;
using System.Runtime.InteropServices;
public static class GuardUi {
 [StructLayout(LayoutKind.Sequential)] public struct ThreadInfo {
    public uint Size, Flags;
    public IntPtr Active, Focus, Capture, Menu, Move, Caret;
    public Rect Bounds;
 }
 [DllImport("user32.dll")] static extern bool GetGUIThreadInfo(uint thread, ref ThreadInfo info);
 [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr window, IntPtr process);
 [DllImport("user32.dll")] static extern int GetDlgCtrlID(IntPtr window);
 public static int FocusId(IntPtr window) {return GetDlgCtrlID(Focused(window));}
 public static IntPtr Focused(IntPtr window) {
    var info = new ThreadInfo { Size=(uint)Marshal.SizeOf(typeof(ThreadInfo)) };
    return GetGUIThreadInfo(GetWindowThreadProcessId(window,IntPtr.Zero),ref info) ? info.Focus : IntPtr.Zero;
 }
 [StructLayout(LayoutKind.Sequential)] public struct Rect { public int Left, Top, Right, Bottom; }
 [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr window, out Rect bounds);
 [DllImport("dwmapi.dll")] public static extern int DwmGetWindowAttribute(IntPtr window, uint attribute, out Rect bounds, int size);
 [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr window);
 [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr FindWindow(string name, string title);
 [DllImport("user32.dll")] public static extern IntPtr GetDlgItem(IntPtr window, int id);
 [DllImport("user32.dll")] public static extern bool IsWindowEnabled(IntPtr window);
 [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr window);
 [DllImport("user32.dll")] public static extern IntPtr SendMessage(IntPtr window, uint message, IntPtr value, IntPtr data);
 [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr window, uint message, IntPtr value, IntPtr data);
 [DllImport("user32.dll")] public static extern IntPtr SetThreadDpiAwarenessContext(IntPtr context);
 [DllImport("user32.dll")] public static extern uint GetDpiForWindow(IntPtr window);
 [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr window, IntPtr after, int x, int y, int w, int h, uint flags);
}
'@
[void][GuardUi]::SetThreadDpiAwarenessContext([IntPtr](-4))

function Wait-For([scriptblock]$Condition, [string]$Description) {
    for ($i = 0; $i -lt 160; $i++) {
        if (& $Condition) { return }
        Start-Sleep -Milliseconds 100
    }
    throw "Timed out waiting for $Description."
}

function Save-Window([IntPtr]$Handle, [string]$Name) {
    $rect = [GuardUi+Rect]::new()
    [void][GuardUi]::SetForegroundWindow($Handle)
    Start-Sleep -Milliseconds 250
    if ([GuardUi]::DwmGetWindowAttribute($Handle, 9, [ref]$rect, 16) -ne 0) { throw "Window frame not found for $Name." }
    $bitmap = [Drawing.Bitmap]::new(($rect.Right - $rect.Left), ($rect.Bottom - $rect.Top))
    $graphics = [Drawing.Graphics]::FromImage($bitmap)
    try {
        $graphics.CopyFromScreen($rect.Left, $rect.Top, 0, 0, $bitmap.Size)
        $bitmap.Save((Join-Path $Output $Name), [Drawing.Imaging.ImageFormat]::Png)
    } finally {
        $graphics.Dispose()
        $bitmap.Dispose()
    }
}

if ($TestKeyboard) {
    $Output=(Resolve-Path -LiteralPath $Output).Path
    $dashboard=[GuardUi]::FindWindow('FW3Guard.Window','FW3 Guard')
    if ($dashboard -eq [IntPtr]::Zero -or [GuardUi]::FindWindow('FW3Guard.Options','FW3 Guard 옵션') -ne [IntPtr]::Zero) {
        throw 'Run Guard with the options window closed.'
    }
    [void][GuardUi]::PostMessage($dashboard,0x111,104,0)
    Wait-For { [GuardUi]::FindWindow('FW3Guard.Options','FW3 Guard 옵션') -ne [IntPtr]::Zero } 'options'
    $options=[GuardUi]::FindWindow('FW3Guard.Options','FW3 Guard 옵션')
    try {
        [void][GuardUi]::SetForegroundWindow($options)
        Wait-For { [GuardUi]::IsWindowEnabled([GuardUi]::GetDlgItem($options,500)) } 'menu'
        [void][GuardUi]::SendMessage($options,0x111,500,0)
        function Send-GuardKey([int]$Key) {
            [void][GuardUi]::SetForegroundWindow($options)
            $from=[GuardUi]::FocusId($options)
            $destination=[GuardUi]::Focused($options)
            if ($destination -eq [IntPtr]::Zero) {$destination=$options}
            if (![GuardUi]::PostMessage($destination,0x100,$Key,1)) {throw 'Key delivery failed'}
            Wait-For { $id=[GuardUi]::FocusId($options); $id -gt 0 -and $id -ne $from } "key $Key from $from"

            [GuardUi]::FocusId($options)
        }
        if ([GuardUi]::FocusId($options) -ne 500 -and (Send-GuardKey 117) -ne 500) {throw 'F6 menu'}
        if ((Send-GuardKey 40) -ne 501) {throw 'Down'}
        if ((Send-GuardKey 38) -ne 500) {throw 'Up'}
        if ((Send-GuardKey 9) -ne 501) {throw "Tab $([GuardUi]::FocusId($options))"}
        for ($i=502;$i -le 510;$i++) {
            if ($i -gt 506 -and $i -lt 510) {continue}
            if ((Send-GuardKey 9) -ne $i) {throw "Tab $i"}
        }
        if ((Send-GuardKey 39) -ne 511 -or (Send-GuardKey 37) -ne 510) {throw 'Tab arrows'}
        if ((Send-GuardKey 117) -ne 500) {throw 'Return to menu'}
        $field=Send-GuardKey 117
        if ($field -le 0 -or ($field -ge 500 -and $field -le 513)) {throw "F6 content $field"}
        Save-Window $options 'keyboard-focus.png'
        "Keyboard navigation passed, content control $field"
    } finally {
        [void][GuardUi]::PostMessage($options,0x10,0,0)
    }
    return
}

$gui = Join-Path $PSScriptRoot 'build/Release/FW3GuardApp.exe'
$cli = Join-Path $PSScriptRoot 'build/Release/fw3guard.exe'
$proxyBefore = & $cli status --json | ConvertFrom-Json
$before = $proxyBefore.protection
if ([GuardUi]::FindWindow('FW3Guard.Window', 'FW3 Guard') -ne [IntPtr]::Zero) { throw 'Close the existing FW3 Guard dashboard before running this test.' }
if (($TestSwitch -or $TestRecovery) -and $before -ne 'inactive') {
    throw 'Turn protection off before running the switch and recovery integration tests.'
}
$preferencesPath = Join-Path ([Environment]::GetFolderPath('MyDocuments')) 'FW3 Data/FW3 Guard/preferences.txt'
$layoutPreferences = if ($TestLayout -and (Test-Path -LiteralPath $preferencesPath)) {
    [IO.File]::ReadAllBytes($preferencesPath)
}
$app = Start-Process -FilePath $gui -PassThru
try {
    Wait-For {
        $app.Refresh()
        $app.MainWindowHandle -ne [IntPtr]::Zero -and
            [GuardUi]::IsWindowEnabled([GuardUi]::GetDlgItem($app.MainWindowHandle, 103))
    } 'dashboard startup'
    $main = $app.MainWindowHandle
    $toggle = [GuardUi]::GetDlgItem($main, 101)
    if ($TestSwitch) {
        if ([GuardUi]::SendMessage($toggle, 0xF0, 0, 0).ToInt32() -ne 0) { throw 'Switch starts checked while inactive.' }
        [void][GuardUi]::PostMessage($toggle, 0xF5, 0, 0)
        Wait-For { [GuardUi]::SendMessage($toggle, 0xF0, 0, 0).ToInt32() -eq 1 } 'confirmed protection start'
        if ((& $cli status --json | ConvertFrom-Json).protection -ne 'active') { throw 'Switch is checked before protection is active.' }
        Save-Window $main 'FW3Guard-dashboard.png'
        [void][GuardUi]::PostMessage($toggle, 0xF5, 0, 0)
        Wait-For { [GuardUi]::SendMessage($toggle, 0xF0, 0, 0).ToInt32() -eq 0 } 'confirmed protection stop'
        if ((& $cli status --json | ConvertFrom-Json).protection -ne 'inactive') { throw 'Switch cleared before protection stopped.' }
        $hadPreferences = Test-Path -LiteralPath $preferencesPath
        $original = if ($hadPreferences) { [IO.File]::ReadAllBytes($preferencesPath) }
        try {
            [IO.File]::WriteAllLines($preferencesPath, [string[]]@('inspect-host=*', ('certificate=' + ('0' * 40))))
            [void][GuardUi]::SendMessage($toggle, 0xF5, 0, 0)
            Wait-For { [GuardUi]::IsWindowEnabled($toggle) } 'the failed start to return'
            if ([GuardUi]::SendMessage($toggle, 0xF0, 0, 0).ToInt32() -ne 0 -or
                ((& $cli status --json | ConvertFrom-Json).protection -ne 'inactive')) {
                throw 'The switch displayed protection after a failed start.'
            }
        } finally {
            if ($hadPreferences) { [IO.File]::WriteAllBytes($preferencesPath, $original) }
            else { Remove-Item -LiteralPath $preferencesPath }
        }
    } else {
        Save-Window $main 'FW3Guard-dashboard.png'
    }
    if ($TestRecovery) {
        [void][GuardUi]::PostMessage($toggle, 0xF5, 0, 0)
        Wait-For { [GuardUi]::SendMessage($toggle, 0xF0, 0, 0).ToInt32() -eq 1 } 'test worker startup'
        $processes = @(Get-CimInstance Win32_Process -Filter "Name='fw3guard.exe'" | Where-Object ExecutablePath -eq $cli)
        $worker = @($processes | Where-Object CommandLine -like '*--worker*')
        if ($worker.Count -ne 1) { throw 'Could not identify the isolated test worker.' }
        $watchdog = @($processes | Where-Object CommandLine -like "*--watch $($worker[0].ProcessId)")
        if ($watchdog.Count -ne 1) { throw 'Could not identify the isolated test watchdog.' }
        Stop-Process -Id $watchdog[0].ProcessId -ErrorAction Stop
        Stop-Process -Id $worker[0].ProcessId -ErrorAction Stop
        Wait-For {
            $current = & $cli status --json | ConvertFrom-Json
            $current.protection -eq 'inactive' -and -not $current.autoConfig -and
                [GuardUi]::SendMessage($toggle, 0xF0, 0, 0).ToInt32() -eq 0
        } 'Windows PAC to recover after both test processes exit'
        $normal = Invoke-WebRequest 'https://example.com/' -TimeoutSec 8
        if ($normal.StatusCode -ne 200) { throw 'Normal HTTPS failed after PAC recovery.' }
        'Forced worker and watchdog exit: restored the PAC and normal HTTPS.'
    }
    [void][GuardUi]::PostMessage($main, 0x111, 104, 0)
    $title = 'FW3 Guard ' + [char]0xC635 + [char]0xC158
    Wait-For { [GuardUi]::FindWindow('FW3Guard.Options', $title) -ne [IntPtr]::Zero } 'the separate options window'
    $options = [GuardUi]::FindWindow('FW3Guard.Options', $title)
    Save-Window $options 'FW3Guard-filter-options.png'
    [void][GuardUi]::SendMessage($options, 0x111, 512, 0)
    Save-Window $options 'FW3Guard-threat-options.png'
    [void][GuardUi]::SendMessage($options, 0x111, 204, 0)
    Save-Window $options 'FW3Guard-dns-options.png'
    [void][GuardUi]::SendMessage($options, 0x111, 201, 0)
    Save-Window $options 'FW3Guard-protection-options.png'
    [void][GuardUi]::SendMessage($options, 0x111, 205, 0)
    Save-Window $options 'FW3Guard-theme-options.png'
    [void][GuardUi]::PostMessage($main, 0x111, 405, 0)
    $historyRefresh = [GuardUi]::GetDlgItem($options, 433)
    Wait-For { [GuardUi]::IsWindowVisible($historyRefresh) -and [GuardUi]::IsWindowEnabled($historyRefresh) } 'recent block history from the tray command'
    if ($before -eq 'inactive') { Save-Window $options 'FW3Guard-history-options.png' }
    [void][GuardUi]::SendMessage($options, 0x111, 501, 0)
    if (-not (& $cli exceptions list)) { Save-Window $options 'FW3Guard-history-exceptions.png' }
    [void][GuardUi]::SendMessage($options, 0x111, 207, 0)
    $portRefresh = [GuardUi]::GetDlgItem($options, 435)
    $portList = [GuardUi]::GetDlgItem($options, 318)
    Wait-For { [GuardUi]::IsWindowVisible($portList) -and [GuardUi]::IsWindowEnabled($portRefresh) } 'app port discovery'
    $visiblePorts = [GuardUi]::SendMessage($portList, 0x18B, 0, 0).ToInt32()
    $cliPorts = @(& $cli ports list).Count
    if ($LASTEXITCODE -ne 0 -or ($visiblePorts -eq 0 -and $cliPorts -gt 0)) { throw 'The app port list did not render the scan.' }
    Save-Window $options 'FW3Guard-app-ports.png'
    [void][GuardUi]::SendMessage($options, 0x111, 205, 0)
    if ($TestLayout) {
        [void][GuardUi]::SendMessage($options, 0x111, 262, 0)
        Wait-For {
            (Test-Path -LiteralPath $preferencesPath) -and
                ((Get-Content -LiteralPath $preferencesPath -TotalCount 1) -eq 'theme=dark') -and
                [GuardUi]::IsWindowEnabled([GuardUi]::GetDlgItem($options, 506))
        } 'dark theme to apply'
        $scale = [GuardUi]::GetDpiForWindow($options) / 96
        if (-not [GuardUi]::SetWindowPos($options, 0, 0, 0, [int](660 * $scale), [int](530 * $scale), 6)) {
            throw 'Could not test the minimum options layout.'
        }
        [void][GuardUi]::SendMessage($options, 0x111, 204, 0)
        $list = [GuardUi+Rect]::new()
        $input = [GuardUi+Rect]::new()
        $test = [GuardUi+Rect]::new()
        if (-not [GuardUi]::GetWindowRect([GuardUi]::GetDlgItem($options, 310), [ref]$list) -or
            -not [GuardUi]::GetWindowRect([GuardUi]::GetDlgItem($options, 311), [ref]$input) -or
            -not [GuardUi]::GetWindowRect([GuardUi]::GetDlgItem($options, 223), [ref]$test) -or
            $list.Left -ne $input.Left -or $list.Bottom -ge $input.Top -or $input.Bottom -ge $test.Top) {
            throw 'The minimum DNS layout is misaligned.'
        }
        Save-Window $options 'FW3Guard-dns-dark.png'
    }
    if ($TestSwitch) {
        [void][GuardUi]::PostMessage($main, 0x0010, 0, 0)
        Wait-For { -not [GuardUi]::IsWindowVisible($main) -and -not $app.HasExited } 'dashboard hiding to the tray'
        $duplicate = Start-Process -FilePath $gui -PassThru
        if (-not $duplicate.WaitForExit(5000)) { throw 'A second dashboard instance was created.' }
        Wait-For { [GuardUi]::IsWindowVisible($main) } 'tray dashboard reopening'
        [void][GuardUi]::PostMessage($toggle, 0xF5, 0, 0)
        Wait-For { [GuardUi]::SendMessage($toggle, 0xF0, 0, 0).ToInt32() -eq 1 } 'protection before tray exit'
        [void][GuardUi]::PostMessage($main, 0x111, 404, 0)
        Wait-For { $app.HasExited } 'tray exit'
        $proxyAfter = & $cli status --json | ConvertFrom-Json
        foreach ($field in 'protection','manualProxy','autoConfig','autoDetection') {
            if ($proxyAfter.$field -ne $proxyBefore.$field) { throw "Tray exit did not restore $field." }
        }
        Wait-For {
            -not (Get-CimInstance Win32_Process -Filter "Name='fw3guard.exe'" | Where-Object ExecutablePath -eq $cli)
        } 'the worker and watchdog to exit'
        'Tray exit restored the prior Windows proxy flags and stopped both processes.'
    }
    'Dashboard and separate options verified.'
} finally {
    if (-not $app.HasExited) { & $cli --close-ui }
    if (($TestSwitch -or $TestRecovery) -and ((& $cli status --json | ConvertFrom-Json).protection -ne 'inactive')) { & $cli stop }
    if ($TestLayout) {
        if ($null -ne $layoutPreferences) { [IO.File]::WriteAllBytes($preferencesPath, $layoutPreferences) }
        elseif (Test-Path -LiteralPath $preferencesPath) { Remove-Item -LiteralPath $preferencesPath }
    }
}
