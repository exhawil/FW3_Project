#pragma once

#include <windows.h>

namespace fw3::transfer::remote {

// Popup tracking and system move/size loops can consume key-up and mouse-up
// without moving keyboard focus. Only resume once every local loop has ended.
class ViewerInputFocus {
public:
    enum class Change { none, suspend, resume, reset };

    [[nodiscard]] bool active() const noexcept {
        return focused_ && !menus_ && !moving_ && !popup_;
    }

    Change popup(bool open) noexcept {
        const bool before = active();
        popup_ = open;
        return transition(before);
    }

    Change message(UINT message) noexcept {
        const bool before = active();
        switch (message) {
        case WM_SETFOCUS: focused_ = true; break;
        case WM_KILLFOCUS: focused_ = false; break;
        case WM_ENTERMENULOOP: ++menus_; break;
        case WM_EXITMENULOOP: if (menus_) --menus_; break;
        case WM_ENTERSIZEMOVE: moving_ = true; break;
        case WM_EXITSIZEMOVE: moving_ = false; break;
        case WM_CANCELMODE: return before ? Change::reset : Change::none;
        default: return Change::none;
        }
        return transition(before);
    }

private:
    Change transition(bool before) const noexcept {
        if (before == active()) return Change::none;
        return before ? Change::suspend : Change::resume;
    }

    unsigned menus_{};
    bool focused_{}, moving_{}, popup_{};
};

} // namespace fw3::transfer::remote
