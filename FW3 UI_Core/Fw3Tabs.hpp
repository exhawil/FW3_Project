#pragma once

#include "Fw3Ui.hpp"

namespace fw3::ui {

inline constexpr UINT tab_close_requested = static_cast<UINT>(-860);
inline constexpr int tab_strip_height = 30;

enum class TabStatus { none, saved, modified };
enum class TabKind { documents, sections };

struct TabCloseNotification {
    NMHDR header;
    int index;
};

class Tabs final {
public:
    // Match the containing panel across theme changes.
    Tabs() = default;
    explicit Tabs(COLORREF Palette::*background) noexcept : background_(background) {}
    [[nodiscard]] int face_height() const noexcept;
    bool create(HWND owner, HINSTANCE instance, UINT id, const Context& ui,
                TabKind kind = TabKind::documents) noexcept;
    [[nodiscard]] HWND window() const noexcept { return window_; }
    void appearance() noexcept;
    bool insert(int index, const wchar_t* title, ToolIcon icon = ToolIcon::none) noexcept;
    void update(int index, const wchar_t* title, TabStatus status = TabStatus::none) noexcept;
    void erase(int index) noexcept;
    void select(int index) noexcept;
    [[nodiscard]] int selected() const noexcept;
    [[nodiscard]] int height() const noexcept;

private:
    COLORREF Palette::*background_ = &Palette::canvas;
    HWND window_{};
    const Context* ui_{};
    TabKind kind_{TabKind::documents};
    detail::BarSlide bar_{};
    int barIndex_ = -1;
    void sync_bar() noexcept;
    int hoverTab_ = -1, hoverClose_ = -1, pressedClose_ = -1;
    bool releasingClose_{};
    bool descriptions_{};
    HWND tooltip_{};
    std::wstring tipText_;
    void clear_tip() noexcept;
    void start_tip(POINT point) noexcept;
    void describe_tip(NMTTDISPINFOW& tip) noexcept;

    bool tab_rect(int index, RECT& bounds) const noexcept;
    RECT close_rect(RECT tab) const noexcept;
    void reset_pointer() noexcept;
    void paint(HDC dc, const RECT& dirty, HDC output) const noexcept;
    void paint_tab(HDC dc, int index, RECT bounds, RECT visible, bool active, bool focused, bool enabled) const noexcept;
    int hit_close(POINT point) const noexcept;
    void set_tab_hover(int index) noexcept;
    void invalidate_close(int index) const noexcept;
    void set_close_hover(int index) noexcept;
    void request_close(int index) const noexcept;
    static LRESULT CALLBACK procedure(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR) noexcept;
};

} // namespace fw3::ui
