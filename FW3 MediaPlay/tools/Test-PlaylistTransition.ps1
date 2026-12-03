param(
    [Parameter(Mandatory)][string]$LeadPath,
    [Parameter(Mandatory)][string]$TargetPath,
    [string]$PlayerPath,
    [string]$MpvPath,
    [ValidateRange(1, 2)][int]$Trials = 2,
    [string]$AudioProbePath,
    [switch]$ManualNext,
    [switch]$OpeningMarkers
)

$ErrorActionPreference = 'Stop'
if (!$PlayerPath) { $PlayerPath = Join-Path $PSScriptRoot '../build/Release/FW3MediaPlay.exe' }
$lead = (Resolve-Path -LiteralPath $LeadPath).ProviderPath
$target = (Resolve-Path -LiteralPath $TargetPath).ProviderPath
$players = [ordered]@{ FW3 = (Resolve-Path -LiteralPath $PlayerPath).ProviderPath }
if ($MpvPath) { $players.mpv = (Resolve-Path -LiteralPath $MpvPath).ProviderPath }
$probe = if ($AudioProbePath) { (Resolve-Path -LiteralPath $AudioProbePath).ProviderPath }
if ($ManualNext -and (!$probe -or $MpvPath)) { throw 'ManualNext expects the FW3 audio probe and FW3 player.' }
if ($OpeningMarkers -and (!$probe -or $ManualNext)) { throw 'OpeningMarkers expects the audio probe and automatic transition.' }
$probeMode = if ($ManualNext) { 'playlist-av-next' } elseif ($OpeningMarkers) { 'playlist-av-opening' } else { 'playlist-av' }

if (-not ('PlaylistTransitionProbe' -as [type])) {
    Add-Type -TypeDefinition @'
using System;
using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Threading;

public static class PlaylistTransitionProbe {
    [StructLayout(LayoutKind.Sequential)]
    struct Rect { public int Left, Top, Right, Bottom; }

    [DllImport("user32.dll")] public static extern IntPtr SetThreadDpiAwarenessContext(IntPtr context);
    [DllImport("user32.dll")] static extern bool GetWindowRect(IntPtr window, out Rect rect);
    [DllImport("user32.dll")] public static extern bool IsZoomed(IntPtr window);
    [DllImport("user32.dll")] static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr window, uint message, IntPtr wParam, IntPtr lParam);
    [DllImport("user32.dll", EntryPoint = "SendMessageTimeoutW")]
    static extern IntPtr SendMessageTimeout(IntPtr window, uint message, IntPtr wParam, IntPtr lParam,
                                             uint flags, uint timeout, out IntPtr result);
    [DllImport("user32.dll")] static extern IntPtr GetDC(IntPtr window);
    [DllImport("user32.dll")] static extern int ReleaseDC(IntPtr window, IntPtr dc);
    [DllImport("gdi32.dll")] static extern uint GetPixel(IntPtr dc, int x, int y);

    public class Result { public double FirstYellowToRedMs, LastYellowToRedMs; }

    public static long? Fw3Statistic(IntPtr window, int id) {
        IntPtr result;
        const uint qaStatistic = 0x8003, abortIfHung = 2;
        if (SendMessageTimeout(window, qaStatistic, new IntPtr(id), IntPtr.Zero,
                               abortIfHung, 200, out result) == IntPtr.Zero || result.ToInt64() < 0)
            return null;
        return result.ToInt64();
    }

    public static double? Fw3StageMs(IntPtr window, int stage) {
        return Fw3Statistic(window, stage) / 1000.0;
    }

    public static Result Measure(IntPtr window) {
        Rect rect;
        if (!GetWindowRect(window, out rect) || !IsZoomed(window))
            throw new InvalidOperationException("A maximized test window is required.");

        int x = (rect.Left + rect.Right) / 2;
        int y = (rect.Top + rect.Bottom) / 2;
        IntPtr screen = GetDC(IntPtr.Zero);
        if (screen == IntPtr.Zero) throw new InvalidOperationException("Cannot read desktop pixels.");

        var clock = Stopwatch.StartNew();
        bool sawBlue = false;
        double firstYellow = -1, lastYellow = -1;
        try {
            while (clock.ElapsedMilliseconds < 8000) {
                if (GetForegroundWindow() != window)
                    throw new InvalidOperationException("The test window lost focus.");

                uint color = GetPixel(screen, x, y);
                if (color != UInt32.MaxValue) {
                    int red = (int)(color & 255);
                    int green = (int)((color >> 8) & 255);
                    int blue = (int)((color >> 16) & 255);
                    double time = clock.Elapsed.TotalMilliseconds;
                    if (blue > 140 && red < 85 && green < 85) sawBlue = true;
                    if (sawBlue && red > 140 && green > 140 && blue < 85) {
                        if (firstYellow < 0) firstYellow = time;
                        lastYellow = time;
                    }
                    if (firstYellow >= 0 && red > 140 && green < 85 && blue < 85) {
                        return new Result {
                            FirstYellowToRedMs = time - firstYellow,
                            LastYellowToRedMs = time - lastYellow
                        };
                    }
                }
                Thread.Sleep(1);
            }
        } finally {
            ReleaseDC(IntPtr.Zero, screen);
        }
        throw new InvalidOperationException("Missing video marker: " +
            (!sawBlue ? "blue" : firstYellow < 0 ? "yellow" : "red") + ".");
    }
}
'@
}

$previousDpi = [PlaylistTransitionProbe]::SetThreadDpiAwarenessContext(-4)
try {
    $fileArguments = '"' + $lead + '" "' + $target + '"'
    foreach ($trial in 1..$Trials) {
        foreach ($kind in $players.Keys) {
            $start = [Diagnostics.ProcessStartInfo]::new()
            $start.FileName = $players[$kind]
            $start.UseShellExecute = $false
            if ($kind -eq 'FW3') {
                $start.Arguments = '--play-list ' + $fileArguments
                $start.EnvironmentVariables['FW3_MEDIA_QA_BACKGROUND'] = '2'
            } else {
                $start.Arguments = '--no-config --terminal=no --hwdec=auto-safe --force-window=yes --window-maximized --volume=100 --volume-gain=-40 -- ' + $fileArguments
            }

            $process = [Diagnostics.Process]::Start($start)
            $window = [IntPtr]::Zero
            try {
                $clock = [Diagnostics.Stopwatch]::StartNew()
                do {
                    $process.Refresh()
                    $window = $process.MainWindowHandle
                    if ($window -ne [IntPtr]::Zero -and [PlaylistTransitionProbe]::IsZoomed($window)) { break }
                    Start-Sleep -Milliseconds 10
                } while (!$process.HasExited -and $clock.ElapsedMilliseconds -lt 4000)

                if ($probe) {
                    $output = & $probe $window.ToInt64() $process.Id $kind.ToLowerInvariant() $probeMode
                    if ($LASTEXITCODE -ne 0) {
                        $adopted = if ($kind -eq 'FW3') { [PlaylistTransitionProbe]::Fw3Statistic($window, 34) }
                        throw "Audio and video transition failed for $kind (prepared source: $adopted). $output"
                    }
                    $measurements = @{}
                    foreach ($part in "$output" -split ' ') {
                        $key, $value = $part -split '=', 2
                        $measurements[$key] = [double]::Parse($value, [Globalization.CultureInfo]::InvariantCulture)
                    }
                    if (!$OpeningMarkers) {
                        $result = @{
                            FirstYellowToRedMs = $measurements.first_yellow_to_red_ms
                            LastYellowToRedMs = $measurements.last_yellow_to_red_ms
                        }
                    }
                } else {
                    $result = [PlaylistTransitionProbe]::Measure($window)
                }
                $row = [ordered]@{
                    Trial = $trial
                    Player = $kind
                    PreviousShutdownMs = $(if ($kind -eq 'FW3') { [PlaylistTransitionProbe]::Fw3StageMs($window, 6) })
                    OpenMetadataMs = $(if ($kind -eq 'FW3') { [PlaylistTransitionProbe]::Fw3StageMs($window, 20) })
                    OpenFirstReadyMs = $(if ($kind -eq 'FW3') { [PlaylistTransitionProbe]::Fw3StageMs($window, 23) })
                    OpenPlayingMs = $(if ($kind -eq 'FW3') { [PlaylistTransitionProbe]::Fw3StageMs($window, 25) })
                }
                if ($OpeningMarkers) {
                    $row.FirstYellowToGreenMs = $measurements.first_yellow_to_green_ms
                    $row.LastYellowToGreenMs = $measurements.last_yellow_to_green_ms
                    if ($kind -eq 'FW3') {
                        $row.UsedPreparedSource = [PlaylistTransitionProbe]::Fw3Statistic($window, 34) -eq 1
                    }
                } else {
                    $row.FirstYellowToRedMs = [Math]::Round($result.FirstYellowToRedMs, 1)
                    $row.LastYellowToRedMs = [Math]::Round($result.LastYellowToRedMs, 1)
                }
                if ($probe) {
                    $row.AudioPacketGapMs = $measurements.audio_packet_gap_ms
                    $row.NewAudioPacketMinusVideoMs = $measurements.new_audio_packet_minus_video_ms
                    $row.OldAudioAfterTarget = $measurements.old_audio_after_target
                    $row.OldVideoAfterTarget = [bool]$measurements.old_video_after_target
                }
                if ($ManualNext) {
                    $row.RequestToVideoMs = $measurements.request_to_video_ms
                    $row.RequestToAudioPacketMs = $measurements.request_to_audio_packet_ms
                    $row.UsedPreparedSource = [bool]$measurements.used_prepared_source
                }
                [pscustomobject]$row
            } finally {
                if (!$process.HasExited) {
                    if ($window -ne [IntPtr]::Zero) {
                        [void][PlaylistTransitionProbe]::PostMessage($window, 0x10, 0, 0)
                    }
                    if (!$process.WaitForExit(1700)) { $process.Kill() }
                }
                $process.Dispose()
            }
        }
    }
} finally {
    if ($previousDpi -ne [IntPtr]::Zero) {
        [void][PlaylistTransitionProbe]::SetThreadDpiAwarenessContext($previousDpi)
    }
}
