#pragma once
#include <windows.h>
#include "Fw3Ui.hpp"
#include <filesystem>
#include <functional>
#include <memory>

namespace fw3::text {
inline constexpr UINT readerToolbarChanged = WM_APP + 4;
inline constexpr UINT readerToggleWrap = WM_APP + 5;
inline constexpr UINT readerOptionBase = 10000;
struct ReaderPreferences {
    fw3::ui::Theme theme;
    bool smooth;
    bool wrap;
};

struct ReaderPane {
    virtual void apply_preferences(ReaderPreferences prefs) = 0;
    virtual void append_options(HMENU menu) = 0;
    virtual void option(int id) = 0;
    virtual ~ReaderPane() = default;
    virtual HWND hwnd() const noexcept = 0;
    virtual int toolbar_height() const noexcept = 0;
    virtual bool translate(MSG& message) = 0;
    virtual void leave_fullscreen() = 0;
};
std::unique_ptr<ReaderPane> create_reader(HWND parent, HINSTANCE instance,
    const std::filesystem::path& path, size_t page, ReaderPreferences prefs,
    std::function<void(std::filesystem::path)> openFile);
}
