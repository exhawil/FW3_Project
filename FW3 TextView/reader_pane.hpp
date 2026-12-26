#pragma once
#include <windows.h>
#include <filesystem>
#include <functional>
#include <memory>

namespace fw3::text {
inline constexpr UINT readerToolbarChanged = WM_APP + 4;
struct ReaderPane {
    virtual ~ReaderPane() = default;
    virtual HWND hwnd() const noexcept = 0;
    virtual int toolbar_height() const noexcept = 0;
    virtual bool translate(MSG& message) = 0;
    virtual void leave_fullscreen() = 0;
};
std::unique_ptr<ReaderPane> create_reader(HWND parent, HINSTANCE instance,
    const std::filesystem::path& path, size_t page,
    std::function<void(std::filesystem::path)> openFile);
}
