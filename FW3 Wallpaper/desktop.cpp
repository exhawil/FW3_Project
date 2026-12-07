#include "desktop.hpp"
#include <algorithm>
#include <cstdlib>

DesktopLayer find_desktop_layer() {
    const HWND shell = GetShellWindow();
    if (!shell) return {};

    // Prepare Explorer's wallpaper layer before using either desktop layout.
    // On a raised desktop, the icon view can otherwise cover the wallpaper.
    DWORD_PTR ignored{};
    SendMessageTimeoutW(shell, 0x052C, 0x0D, 1, SMTO_ABORTIFHUNG | SMTO_BLOCK, 500, &ignored);

    const auto raised = (GetWindowLongPtrW(shell, GWL_EXSTYLE) & WS_EX_NOREDIRECTIONBITMAP) != 0;
    if (raised) {
        const HWND icons = FindWindowExW(shell, nullptr, L"SHELLDLL_DefView", nullptr);
        if (icons) return {shell, icons, true};
    }

    // Earlier Explorer layouts expose a separate WorkerW below the icons.
    for (HWND top = GetTopWindow(nullptr); top; top = GetWindow(top, GW_HWNDNEXT)) {
        if (!FindWindowExW(top, nullptr, L"SHELLDLL_DefView", nullptr)) continue;
        const HWND worker = FindWindowExW(nullptr, top, L"WorkerW", nullptr);
        if (worker && !FindWindowExW(worker, nullptr, L"SHELLDLL_DefView", nullptr)) {
            DWORD shellPid{}, workerPid{};
            GetWindowThreadProcessId(shell, &shellPid);
            GetWindowThreadProcessId(worker, &workerPid);
            if (shellPid == workerPid) return {worker, HWND_TOP, false};
        }
    }
    return {};
}

std::vector<DisplayMonitor> desktop_monitors() {
    std::vector<DisplayMonitor> displays;
    EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR monitor, HDC, LPRECT, LPARAM context) -> BOOL {
        MONITORINFOEXW info{};
        info.cbSize = sizeof(info);
        if (!GetMonitorInfoW(monitor, &info)) return TRUE;
        DISPLAY_DEVICEW device{};
        device.cb = sizeof(device);
        EnumDisplayDevicesW(info.szDevice, 0, &device, EDD_GET_DEVICE_INTERFACE_NAME);
        const wchar_t* suffix = info.szDevice;
        while (*suffix && (*suffix < L'0' || *suffix > L'9')) ++suffix;
        DisplayMonitor display{monitor, info.rcMonitor,
            device.DeviceID[0] ? device.DeviceID : info.szDevice,
            device.DeviceString[0] ? device.DeviceString : info.szDevice,
            static_cast<unsigned>(wcstoul(suffix, nullptr, 10)), (info.dwFlags & MONITORINFOF_PRIMARY) != 0};
        reinterpret_cast<std::vector<DisplayMonitor>*>(context)->push_back(std::move(display));
        return TRUE;
    }, reinterpret_cast<LPARAM>(&displays));
    std::sort(displays.begin(), displays.end(), [](const auto& a, const auto& b) {
        if (a.primary != b.primary) return a.primary;
        return a.source < b.source;
    });
    return displays;
}
