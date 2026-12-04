#pragma once

#include "Fw3Ui.hpp"

namespace fw3::ui {

inline constexpr UINT tab_close_requested = static_cast<UINT>(-860);
inline constexpr int tab_strip_height = 30;

enum class TabStatus { none, saved, modified };

struct TabCloseNotification {
    NMHDR header;
    int index;
};

class Tabs final {
public:
    bool create(HWND owner, HINSTANCE instance, UINT id, const Context& ui) noexcept;
    [[nodiscard]] HWND window() const noexcept { return window_; }
    void appearance() noexcept;
    bool insert(int index, const wchar_t* title) noexcept;
    void update(int index, const wchar_t* title, TabStatus status = TabStatus::none) noexcept;
    void erase(int index) noexcept;
    void select(int index) noexcept;
    [[nodiscard]] int selected() const noexcept;

private:
    HWND window_{};
    const Context* ui_{};
    int hoverTab_ = -1, hoverClose_ = -1, pressedClose_ = -1;

    bool tab_rect(int index, RECT& bounds) const noexcept;
    RECT close_rect(RECT tab) const noexcept;
    void paint(HDC dc) const noexcept;
    void paint_tab(HDC dc, int index, RECT bounds, bool active, bool focused, bool enabled) const noexcept;
    int hit_close(POINT point) const noexcept;
    void set_tab_hover(int index) noexcept;
    void invalidate_close(int index) const noexcept;
    void set_close_hover(int index) noexcept;
    void request_close(int index) const noexcept;
    static LRESULT CALLBACK procedure(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR) noexcept;
};

} // namespace fw3::ui
