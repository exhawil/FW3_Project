#pragma once
#include "widget_layout.hpp"
#include "../FW3 UI_Core/Fw3Data.hpp"

inline std::filesystem::path preferences_path() {
    auto path = fw3::data::directory(L"FW3 Wallpaper");
    if (!path.empty()) path /= L"settings.ini";
    return path;
}

inline WidgetLayout read_widget_layout(const std::filesystem::path& path) {
    WidgetLayout layout;
    if (!path.empty())
        WidgetLayout::unpack(GetPrivateProfileIntW(L"Widgets", L"Layout", layout.packed(), path.c_str()), layout);
    return layout;
}
