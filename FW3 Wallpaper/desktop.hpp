#pragma once
#include <windows.h>
#include <string>
#include <vector>

inline constexpr wchar_t controlClass[] = L"FW3.Wallpaper.Control.v1";
inline constexpr wchar_t settingsWindowClass[] = L"FW3.Wallpaper.Settings.v1";
inline constexpr wchar_t surfaceClass[] = L"FW3.Wallpaper.Surface.v1";
inline constexpr UINT controlMessage = WM_APP + 70;

enum class Command : WPARAM {
    start = 1, stop, show, quit, active, presents, displayed, transitions, animating, surface,
    lastError, lastPresent, minuteKey, monitor, clockOptions, setClockOptions, exitIfIdle,
    fullscreen, exitFullscreen, fullscreenActive, widgetLayout, setWidgetLayout, upgradeState, covered
};

inline constexpr unsigned restoreWallpaper = 1, restoreSettings = 2;

struct DesktopLayer {
    HWND parent{}, after{};
    bool raised{};
};

DesktopLayer find_desktop_layer();

struct DisplayMonitor {
    HMONITOR handle{};
    RECT bounds{};
    std::wstring id, label;
    unsigned source{};
    bool primary{};
};

std::vector<DisplayMonitor> desktop_monitors();
