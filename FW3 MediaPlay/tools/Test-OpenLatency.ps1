param(
    [Parameter(Mandatory)][string]$ColorSample,
    [string]$PlayerPath,
    [string]$SwitchSource,
    [ValidateRange(1, 2)][int]$Trials = 2,
    [switch]$Stages
)

$ErrorActionPreference = 'Stop'
if (!$PlayerPath) { $PlayerPath = Join-Path $PSScriptRoot '../build/Release/FW3MediaPlay.exe' }
if (!$SwitchSource) { $SwitchSource = Join-Path $PSScriptRoot '../../play.webm' }
$player = (Resolve-Path -LiteralPath $PlayerPath).Path
$sample = (Resolve-Path -LiteralPath $ColorSample).Path
$largeSource = (Resolve-Path -LiteralPath $SwitchSource).Path

Add-Type -TypeDefinition @"
using System;
using System.Runtime.InteropServices;

public static class OpenLatencyWindow {
    [StructLayout(LayoutKind.Sequential)] struct Rect { public int Left, Top, Right, Bottom; }
    [StructLayout(LayoutKind.Sequential)] struct CopyData { public IntPtr Tag; public int Bytes; public IntPtr Data; }
    [DllImport("user32.dll")] public static extern IntPtr SetThreadDpiAwarenessContext(IntPtr context);
    [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr window, uint msg, IntPtr wp, IntPtr lp);
    [DllImport("user32.dll")] public static extern IntPtr SendMessage(IntPtr window, uint msg, IntPtr wp, IntPtr lp);
    [DllImport("user32.dll")] static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] static extern bool IsZoomed(IntPtr window);
    [DllImport("user32.dll")] static extern IntPtr GetDlgItem(IntPtr window, int id);
    [DllImport("user32.dll")] static extern IntPtr GetDC(IntPtr window);
    [DllImport("user32.dll")] static extern int ReleaseDC(IntPtr window, IntPtr dc);
    [DllImport("user32.dll")] static extern bool GetWindowRect(IntPtr window, out Rect bounds);

    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    static extern IntPtr FindWindowEx(IntPtr parent, IntPtr after, string cls, string title);
    [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr window, out uint pid);
    [DllImport("user32.dll", EntryPoint = "SendMessageTimeoutW")]
    static extern IntPtr SendFile(IntPtr window, uint msg, IntPtr source, ref CopyData data,
                                 uint flags, uint timeout, out IntPtr result);
    [DllImport("gdi32.dll")] static extern uint GetPixel(IntPtr dc, int x, int y);

    public static IntPtr Find(uint pid, string title) {
        IntPtr window = IntPtr.Zero;
        while ((window = FindWindowEx(IntPtr.Zero, window, "FW3 MediaPlay", title)) != IntPtr.Zero) {
            uint owner;
            GetWindowThreadProcessId(window, out owner);
            if (owner == pid) return window;
        }
        return IntPtr.Zero;
    }

    public static bool Open(IntPtr window, string path) {
        var data = new CopyData { Tag = new IntPtr(0x465733), Bytes = (path.Length + 1) * 2,
                                  Data = Marshal.StringToHGlobalUni(path) };
        try {
            IntPtr result;
            return SendFile(window, 0x004A, IntPtr.Zero, ref data, 2, 6000, out result) != IntPtr.Zero &&
                   result.ToInt64() == 1;
        } finally {
            Marshal.FreeHGlobal(data.Data);
        }
    }

    public static bool IsReady(IntPtr window) {
        var volume = GetDlgItem(window, 105);
        return window != IntPtr.Zero && IsZoomed(window) && GetForegroundWindow() == window &&
               volume != IntPtr.Zero && SendMessage(volume, 0x400, IntPtr.Zero, IntPtr.Zero).ToInt64() == 1;
    }

    public static bool IsRed(IntPtr window) {
        if (GetForegroundWindow() != window) throw new InvalidOperationException("The test player lost foreground focus.");
        var viewport = FindWindowEx(window, IntPtr.Zero, "FW3.MediaPlay.Video", null);
        Rect box;
        if (viewport == IntPtr.Zero || !GetWindowRect(viewport, out box)) return false;
        var dc = GetDC(IntPtr.Zero);
        if (dc == IntPtr.Zero) return false;
        var value = GetPixel(dc, (box.Left + box.Right) / 2, (box.Top + box.Bottom) / 2);
        ReleaseDC(IntPtr.Zero, dc);
        return (value & 0xff) > 140 && ((value >> 8) & 0xff) < 85 && ((value >> 16) & 0xff) < 85;
    }
}
"@
[void][OpenLatencyWindow]::SetThreadDpiAwarenessContext(-4)

function Wait-For([scriptblock]$Condition, [string]$Failure) {
    $deadline = [Diagnostics.Stopwatch]::StartNew()
    while (!(& $Condition)) {
        if ($process.HasExited -or $deadline.ElapsedMilliseconds -ge 6500) { throw $Failure }
        Start-Sleep -Milliseconds 5
    }
}

function Measure-Open([string]$Mode) {
    $clock = [Diagnostics.Stopwatch]::StartNew()
    if (![OpenLatencyWindow]::Open($window, $sample)) { throw 'Test file open was not accepted.' }
    $submitMs = $clock.Elapsed.TotalMilliseconds
    Wait-For { [OpenLatencyWindow]::IsRed($window) } 'First reference frame was not displayed.'
    $firstFrameMs = $clock.Elapsed.TotalMilliseconds
    Wait-For { [OpenLatencyWindow]::Find($process.Id, $sampleTitle) -eq $window } 'Playback did not begin.'
    $measurement = [ordered]@{
        Trial = $trial
        Mode = $Mode
        SubmitMs = [Math]::Round($submitMs, 1)
        PreviousShutdownMs = [OpenLatencyWindow]::SendMessage($window, 0x8003, 6, 0).ToInt64() / 1000
        PreviousEngineAgile = [OpenLatencyWindow]::SendMessage($window, 0x8003, 7, 0).ToInt64() -eq 1
        FirstFrameMs = [Math]::Round($firstFrameMs, 1)
        PlaybackStatusMs = [Math]::Round($clock.Elapsed.TotalMilliseconds, 1)
    }
    if ($Stages) {
        $names = 'MetadataMs', 'FormatMs', 'CanPlayThroughMs', 'FirstFrameReadyMs', 'PrerollStepMs', 'PlayingMs', 'ClockRequestMs',
                 'OutputProbeStartMs', 'OutputProbeEndMs', 'PositionSaveStartMs', 'PositionSaveEndMs'
        for ($index = 0; $index -lt $names.Count; ++$index) {
            $ticks = [OpenLatencyWindow]::SendMessage($window, 0x8003, (20 + $index), 0).ToInt64()
            $measurement[$names[$index]] = if ($ticks -ge 0) { $ticks / 1000 }
        }
        if ($null -eq $measurement.MetadataMs -or $null -eq $measurement.ClockRequestMs -or $null -eq $measurement.PlayingMs) {
            throw 'Required open-stage diagnostics are missing. Build the player with open-stage diagnostics.'
        }
    }
    [pscustomobject]$measurement
}

$separator = ' ' + [char]0x2014 + ' FW3 MediaPlay'
$sampleTitle = [IO.Path]::GetFileName($sample) + $separator
$largeTitle = [IO.Path]::GetFileName($largeSource) + $separator
foreach ($trial in 1..$Trials) {
    $start = New-Object Diagnostics.ProcessStartInfo
    $start.FileName = $player
    $start.UseShellExecute = $false
    $start.EnvironmentVariables['FW3_MEDIA_QA_BACKGROUND'] = '2'
    $process = [Diagnostics.Process]::Start($start)
    $window = [IntPtr]::Zero
    try {
        Wait-For { [OpenLatencyWindow]::IsReady([OpenLatencyWindow]::Find($process.Id, 'FW3 MediaPlay')) } 'Maximized 1% volume test window did not become ready.'
        $window = [OpenLatencyWindow]::Find($process.Id, 'FW3 MediaPlay')
        Measure-Open 'first'
        if (![OpenLatencyWindow]::Open($window, $largeSource)) { throw 'Switch source open was not accepted.' }
        Wait-For { [OpenLatencyWindow]::Find($process.Id, $largeTitle) -eq $window -and
                   ![OpenLatencyWindow]::IsRed($window) } 'Switch source did not start playback.'
        Start-Sleep -Milliseconds 1000
        if ([OpenLatencyWindow]::IsRed($window)) { throw 'Switch source matches the reference frame.' }
        Measure-Open 'switch'
    } finally {
        if (!$process.HasExited) {
            if ($window -ne [IntPtr]::Zero) { [void][OpenLatencyWindow]::PostMessage($window, 0x10, 0, 0) }
            if (!$process.WaitForExit(2000)) { $process.Kill() }
        }
        $process.Dispose()
    }
}
