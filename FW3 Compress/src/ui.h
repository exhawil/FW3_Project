#pragma once
#include "Fw3Ui.hpp"

namespace ui = fw3::ui;

namespace compress_ui {
inline constexpr wchar_t settingsKey[] = L"FW3 Compress";

inline DWORD setting(const wchar_t* name, DWORD fallback = 0) noexcept {
    return ui::read_setting(settingsKey, name, fallback);
}

inline ui::Theme saved_theme() noexcept {
    return setting(L"Theme") == 1 ? ui::Theme::dark : ui::Theme::light;
}

struct DialogDpi {
    DPI_AWARENESS_CONTEXT previous=SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    ~DialogDpi() { if(previous) SetThreadDpiAwarenessContext(previous); }
};

inline void apply_dialog_dpi(ui::DialogAppearance& appearance, HWND dialog, UINT message, WPARAM wp) noexcept {
    if (message == WM_DPICHANGED || message == WM_SETTINGCHANGE || message == WM_SYSCOLORCHANGE)
        appearance.apply(dialog, message == WM_DPICHANGED ? HIWORD(wp) : GetDpiForWindow(dialog));
}
}
