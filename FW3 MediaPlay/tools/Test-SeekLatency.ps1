param(
    [Parameter(Mandatory)][string]$SamplePath,
    [string]$PlayerPath,
    [string]$ProbePath,
    [string]$MpvPath,
    [switch]$MpvOnly,
    [switch]$FrameTags,
    [ValidateSet('exact', 'single', 'burst', 'pointer', 'paused-tagged', 'audio-track', 'held', 'eof-color', 'release', 'release-av-order', 'held-release-video', 'held-frame-order', 'tap-seek-video', 'tap-seek-mp4-video', 'tap-seek-mp4-baseline', 'tap-frame-order', 'exact-frame-order')][string]$Fw3Mode = 'exact',
    [switch]$NormalWindow,
    [ValidateRange(0, 15)][int[]]$TapPhases,
    [ValidateRange(1, 2)][int]$Trials = 2
)

$ErrorActionPreference = 'Stop'
if (!$PlayerPath) { $PlayerPath = Join-Path $PSScriptRoot '../build/Release/FW3MediaPlay.exe' }
if (!$ProbePath) { $ProbePath = Join-Path $PSScriptRoot '../build/Release/FW3SeekProbe.exe' }
if ($MpvOnly -and !$MpvPath) { throw 'Pass -MpvPath with -MpvOnly.' }
Add-Type -ReferencedAssemblies 'System.Windows.Forms','System.Drawing' -TypeDefinition @"
using System;
using System.Drawing;
using System.Runtime.InteropServices;
using System.Threading;
using System.Windows.Forms;

public static class SeekTestWindow {
    [StructLayout(LayoutKind.Sequential)] struct Rect { public int Left, Top, Right, Bottom; }
    [DllImport("user32.dll")] public static extern IntPtr SetThreadDpiAwarenessContext(IntPtr context);
    [DllImport("user32.dll")] static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] public static extern bool IsZoomed(IntPtr window);
    [DllImport("user32.dll")] static extern int GetWindowRgnBox(IntPtr window, out Rect rect);
    [DllImport("user32.dll")] static extern bool SetWindowPos(IntPtr window, IntPtr after,
        int x, int y, int width, int height, uint flags);
    [DllImport("user32.dll", EntryPoint = "GetWindowLongPtrW")]
    static extern IntPtr GetWindowLongPtr(IntPtr window, int index);
    [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr window, uint msg, IntPtr wp, IntPtr lp);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    static extern IntPtr FindWindowEx(IntPtr parent, IntPtr after, string cls, string title);
    [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr window, out uint pid);

    public static IntPtr FindFw3(uint pid) {
        IntPtr window = IntPtr.Zero;
        while ((window = FindWindowEx(IntPtr.Zero, window, "FW3 MediaPlay", null)) != IntPtr.Zero) {
            uint owner;
            GetWindowThreadProcessId(window, out owner);
            if (owner == pid) return window;
        }
        return IntPtr.Zero;
    }

    public static bool IsBackgroundDot(IntPtr window) {
        Rect area;
        return GetForegroundWindow() != window && (GetWindowLongPtr(window, -20).ToInt64() & 8) != 0 &&
               GetWindowRgnBox(window, out area) == 2 && area.Right - area.Left == 1 && area.Bottom - area.Top == 1;
    }

    public static bool IsMaximizedForeground(IntPtr window) {
        return window != IntPtr.Zero && IsZoomed(window) && GetForegroundWindow() == window;
    }

    // Allow mpv to use a normal-sized render surface with only one pixel exposed.
    sealed class DotWindow : Form {
        protected override bool ShowWithoutActivation { get { return true; } }
        protected override CreateParams CreateParams {
            get {
                var options = base.CreateParams;
                options.ExStyle |= 0x08000000;
                return options;
            }
        }
    }

    public static IntPtr CreateMpvHost() {
        IntPtr handle = IntPtr.Zero;
        var ready = new ManualResetEventSlim();
        var thread = new Thread(() => {
            SetThreadDpiAwarenessContext(new IntPtr(-4));
            var screen = Screen.PrimaryScreen.Bounds;
            using (var host = new DotWindow()) {
                host.ShowInTaskbar = false;
                host.TopMost = true;
                host.FormBorderStyle = FormBorderStyle.None;
                host.StartPosition = FormStartPosition.Manual;
                host.Bounds = new Rectangle(screen.Right - 527, screen.Top + 1 - 350, 1050, 700);
                host.Region = new Region(new Rectangle(525, 350, 1, 1));
                host.Shown += (sender, args) => {
                    handle = host.Handle;
                    SetWindowPos(handle, new IntPtr(-1), 0, 0, 0, 0, 0x13);
                    ready.Set();
                };
                Application.Run(host);
            }
        });
        thread.IsBackground = true;
        thread.SetApartmentState(ApartmentState.STA);
        thread.Start();
        if (!ready.Wait(3000)) throw new InvalidOperationException("mpv test window did not open.");
        ready.Dispose();
        return handle;
    }
}
"@
[void][SeekTestWindow]::SetThreadDpiAwarenessContext(-4)

$sample = (Resolve-Path -LiteralPath $SamplePath).Path
$probe = (Resolve-Path -LiteralPath $ProbePath).Path
$players = [ordered]@{}
if (!$MpvOnly) { $players.fw3 = (Resolve-Path -LiteralPath $PlayerPath).Path }
if ($MpvPath) { $players.mpv = (Resolve-Path -LiteralPath $MpvPath).Path }
$failed = $false

foreach ($trial in 1..$Trials) {
    foreach ($kind in $players.Keys) {
        $start = New-Object Diagnostics.ProcessStartInfo
        $start.FileName = $players[$kind]
        $start.UseShellExecute = $false
        $window = [IntPtr]::Zero
        if ($kind -eq 'mpv') {
            $videoOptions = if ($NormalWindow) { '--force-window=yes --window-maximized' }
                            else {
                                $window = [SeekTestWindow]::CreateMpvHost()
                                '--wid=' + $window.ToInt64()
                            }
            $start.Arguments = '--no-config --terminal=no --hwdec=auto-safe --volume=100 --volume-gain=-40 ' +
                '--input-ipc-server=\\.\pipe\fw3-seek-probe ' + $videoOptions + ' -- "' + $sample + '"'
        } else {
            $start.EnvironmentVariables['FW3_MEDIA_QA_BACKGROUND'] = if($NormalWindow) { '2' } else { '1' }
            $start.Arguments = '"' + $sample + '"'
        }

        $process = $null
        try {
            if ($kind -eq 'mpv' -and !$NormalWindow -and ![SeekTestWindow]::IsBackgroundDot($window)) {
                throw 'mpv test window did not enter one-pixel background mode.'
            }
            $process = [Diagnostics.Process]::Start($start)
            if ($kind -eq 'fw3' -or $NormalWindow) {
                $clock = [Diagnostics.Stopwatch]::StartNew()
                while (!$(if($NormalWindow) { [SeekTestWindow]::IsMaximizedForeground($window) } else { [SeekTestWindow]::IsBackgroundDot($window) }) -and
                    !$process.HasExited -and $clock.ElapsedMilliseconds -lt 4000) {
                    if ($kind -eq 'fw3') {
                        $window = [SeekTestWindow]::FindFw3($process.Id)
                    } else {
                        $process.Refresh()
                        $window = $process.MainWindowHandle
                    }
                    Start-Sleep -Milliseconds 10
                }
                if ($window -eq [IntPtr]::Zero) { throw "Test window did not open for $kind." }
            }
            if ($NormalWindow) {
                if (![SeekTestWindow]::IsMaximizedForeground($window)) { throw "Maximized foreground playback window is missing for $kind." }
            } elseif (![SeekTestWindow]::IsBackgroundDot($window)) {
                throw "Background playback window is invalid for $kind."
            }
            $mode = if ($kind -eq 'fw3' -and $Fw3Mode -in 'paused-tagged', 'held', 'eof-color', 'release', 'release-av-order', 'held-release-video', 'held-frame-order', 'tap-seek-video', 'tap-seek-mp4-video', 'tap-seek-mp4-baseline', 'tap-frame-order', 'exact-frame-order') { $Fw3Mode }
                elseif ($FrameTags) { 'tagged' }
                elseif ($kind -eq 'fw3') { $Fw3Mode }
                else { 'exact' }
            $arguments = @($window.ToInt64(), $process.Id, $kind, $mode)
            if ($mode -like 'tap-seek-*' -and $TapPhases.Count) {
                $arguments += $TapPhases[($trial - 1) % $TapPhases.Count]
            }
            $measurement = & $probe @arguments
            if ($LASTEXITCODE -ne 0) { $failed = $true }
            "trial=$trial player=$kind mode=$mode code=$LASTEXITCODE $measurement"
        } finally {
            if ($window -ne [IntPtr]::Zero) {
                [void][SeekTestWindow]::PostMessage($window, 0x10, 0, 0)
            }
            if ($process) {
                if (!$process.WaitForExit(1500)) { $process.Kill() }
                $process.Dispose()
            }
        }
    }
}
if ($failed) { exit 1 }
