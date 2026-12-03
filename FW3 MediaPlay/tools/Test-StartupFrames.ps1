param(
    [string]$PlayerPath = (Join-Path $PSScriptRoot '../build/Release/FW3MediaPlay.exe'),
    [string]$MediaPath = (Join-Path $PSScriptRoot '../../play.webm'),
    [ValidateRange(15.001, 864000)][double]$DurationSeconds = 255.148,
    [ValidateRange(1, 1000)][double]$FrameRate = 60,
    [ValidateRange(1, 20)][int]$Trials = 2,
    [switch]$NormalWindow = $true,
    [switch]$TraceDrops
)

$ErrorActionPreference = 'Stop'
Add-Type -TypeDefinition @"
using System;
using System.Runtime.InteropServices;

public static class StartupFrames {
    [StructLayout(LayoutKind.Sequential)] public struct Rect { public int Left, Top, Right, Bottom; }
    [DllImport("user32.dll")] public static extern IntPtr SetThreadDpiAwarenessContext(IntPtr context);
    [DllImport("user32.dll")] public static extern IntPtr GetDlgItem(IntPtr owner, int id);
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] public static extern bool IsZoomed(IntPtr window);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr window);
    [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr window, uint msg, IntPtr wp, IntPtr lp);
    [DllImport("user32.dll")] public static extern IntPtr SendMessage(IntPtr window, uint msg, IntPtr wp, IntPtr lp);
    [DllImport("user32.dll")] static extern bool GetWindowRect(IntPtr window, out Rect rect);
    [DllImport("user32.dll")] static extern int GetWindowRgnBox(IntPtr window, out Rect rect);
    [DllImport("user32.dll", EntryPoint = "GetWindowLongPtrW")]
    static extern IntPtr GetWindowLongPtr(IntPtr window, int index);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    static extern IntPtr FindWindowEx(IntPtr parent, IntPtr after, string cls, string title);
    [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr window, out uint pid);
    public static IntPtr PlayerWindow(uint pid, string title) {
        IntPtr window = IntPtr.Zero;
        while ((window = FindWindowEx(IntPtr.Zero, window, "FW3 MediaPlay", title)) != IntPtr.Zero) {
            uint owner;
            GetWindowThreadProcessId(window, out owner);
            if (owner == pid) return window;
        }
        return IntPtr.Zero;
    }

    public static long VisiblePixelBound(IntPtr window) {
        Rect region, area;
        if (GetWindowRgnBox(window, out region) != 2 || !GetWindowRect(window, out area)) return -1;
        return (long)(region.Right - region.Left) * (region.Bottom - region.Top);
    }

    public static bool IsTopmost(IntPtr window) {
        return (GetWindowLongPtr(window, -20).ToInt64() & 0x8) != 0;
    }
}
"@
[void][StartupFrames]::SetThreadDpiAwarenessContext(-4)

$player = (Resolve-Path -LiteralPath $PlayerPath).Path
$video = (Resolve-Path -LiteralPath $MediaPath).Path
$playTitle = ([IO.Path]::GetFileName($video) + ' — FW3 MediaPlay')
$target = [int][Math]::Ceiling(10000 * 15 / $DurationSeconds)
$expectedFrames = [int][Math]::Floor(15 * $FrameRate)
$failed = $false

for ($trial = 1; $trial -le $Trials; ++$trial) {
    $start = New-Object Diagnostics.ProcessStartInfo
    $start.FileName = $player
    $start.Arguments = '"' + $video + '"'
    $start.UseShellExecute = $false
    $start.EnvironmentVariables['FW3_MEDIA_QA_BACKGROUND'] = if ($NormalWindow) { '2' } else { '1' }
    $clock = [Diagnostics.Stopwatch]::StartNew()
    $process = [Diagnostics.Process]::Start($start)
    $window = [IntPtr]::Zero
    try {
        do {
            if ($process.HasExited -or $clock.ElapsedMilliseconds -ge 6000) { throw 'Playback did not start.' }
            $window = [StartupFrames]::PlayerWindow($process.Id, $playTitle)
            if ($window -ne [IntPtr]::Zero) { break }
            Start-Sleep -Milliseconds 15
        } while ($true)

        $playingMs = $clock.ElapsedMilliseconds
        $timeline = [StartupFrames]::GetDlgItem($window, 104)
        if ($timeline -eq [IntPtr]::Zero) { throw 'Playback timeline is missing.' }
        $volume = [StartupFrames]::GetDlgItem($window, 105)
        $volumePercent = [StartupFrames]::SendMessage($volume, 0x400, 0, 0).ToInt32()
        $visiblePixels = [StartupFrames]::VisiblePixelBound($window)
        $topmost = [StartupFrames]::IsTopmost($window)
        if ($volumePercent -ne 1) { throw 'Playback volume must be 1 percent.' }
        if ($NormalWindow) {
            if ($visiblePixels -ge 0 -or ![StartupFrames]::IsZoomed($window) -or
                ![StartupFrames]::IsWindowVisible($window)) { throw 'Maximized playback setup failed.' }
        } elseif ($visiblePixels -ne 1 -or !$topmost -or [StartupFrames]::GetForegroundWindow() -eq $window) {
            throw 'Background playback setup failed.'
        }
        $positionSeconds = 0.0
        $observedDrops = 0
        $dropObservations = [Collections.Generic.List[string]]::new()
        $clockStatistic = if ([StartupFrames]::SendMessage($window, 0x8003, 36, 0).ToInt64() -ge 0) { 36 } else { 5 }
        do {
            if ($process.HasExited -or $clock.ElapsedMilliseconds - $playingMs -ge 18000) {
                throw 'Playback did not reach 15 seconds.'
            }
            $sleep = if ($positionSeconds -ge 14.9) { 1 } elseif ($TraceDrops) { 10 } else { 25 }
            Start-Sleep -Milliseconds $sleep
            $microseconds = [StartupFrames]::SendMessage($window, 0x8003, $clockStatistic, 0).ToInt64()
            if ($microseconds -ge 0) {
                $positionSeconds = $microseconds / 1000000.0
                $reachedTarget = $microseconds -ge 15000000
            } else {
                # Older test builds may expose only the toolbar position.
                $position = [StartupFrames]::SendMessage($timeline, 0x400, 0, 0).ToInt32()
                $positionSeconds = $DurationSeconds * $position / 10000
                $reachedTarget = $position -ge $target
            }
            if ($TraceDrops) {
                $currentDrops = [StartupFrames]::SendMessage($window, 0x8003, 1, 0).ToInt64()
                if ($currentDrops -gt $observedDrops) {
                    $dropObservations.Add(('{0:F3}s ({1})' -f $positionSeconds, $currentDrops))
                    $observedDrops = $currentDrops
                }
            }
        } while (!$reachedTarget)

        $rendered = [StartupFrames]::SendMessage($window, 0x8003, 0, 0).ToInt64()
        $dropped = if ($TraceDrops) { $currentDrops } else { [StartupFrames]::SendMessage($window, 0x8003, 1, 0).ToInt64() }
        $preroll = [StartupFrames]::SendMessage($window, 0x8003, 2, 0).ToInt64()
        if ($rendered -lt $expectedFrames -or $dropped -ne 0 -or $preroll -ne 0) { $failed = $true }
        $result = [ordered]@{
            Trial = $trial
            PlayingEventMs = $playingMs
            SampledAtSeconds = [Math]::Round($positionSeconds, 3)
            Rendered = $rendered
            Dropped = $dropped
            PrerollDropped = $preroll
            VolumePercent = $volumePercent
            WindowMode = if ($NormalWindow) { 'Maximized' } else { 'Topmost one pixel' }
        }
        if ($TraceDrops) { $result.FirstObservedDropTimes = $dropObservations -join ', ' }
        [pscustomobject]$result
    } finally {
        if (!$process.HasExited) {
            if ($window -ne [IntPtr]::Zero) { [void][StartupFrames]::PostMessage($window, 0x10, 0, 0) }
            if (!$process.WaitForExit(2000)) { $process.Kill() }
        }
        $process.Dispose()
    }
}
if ($failed) { exit 1 }
