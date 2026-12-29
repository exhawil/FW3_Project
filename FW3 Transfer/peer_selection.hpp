#pragma once

#include "transfer.hpp"
#include <algorithm>
#include <windows.h>
#include <commctrl.h>

namespace fw3::transfer {

inline int peer_row(std::span<const Peer> peers, std::string_view id) {
    if (id.empty()) return -1;
    const auto found = std::ranges::find(peers, id, &Peer::deviceId);
    return found == peers.end() ? -1 : static_cast<int>(found - peers.begin());
}

inline int restore_peer_row(std::span<const Peer> peers, std::string_view selected) {
    if (!selected.empty()) return peer_row(peers, selected);
    int only = -1;
    for (size_t i = 0; i < peers.size(); ++i) {
        if (!peers[i].online) continue;
        if (only >= 0) return -1;
        only = static_cast<int>(i);
    }
    return only;
}

// OLE can repeat DragOver at the same coordinates while discovery reorders the cards.
// Require a fresh pointer movement before accepting a different recipient there.
struct PeerDropSelection {
    POINTL point{};
    std::string id;
    bool hover(POINTL position, std::string_view candidate) {
        if (position.x == point.x && position.y == point.y && !id.empty() && id != candidate)
            return false;
        if (id != candidate) id = candidate;
        point = position;
        return !id.empty();
    }
    bool matches(const Peer& peer) const { return !id.empty() && id == peer.deviceId; }
};

// Run before IsDialogMessage, which may consume Return as the dialog default.
inline bool handle_peer_key(HWND owner, HWND list, const MSG& message) {
    if (message.message != WM_KEYDOWN || (message.wParam != VK_F6 &&
        (message.wParam != VK_RETURN || message.hwnd != list))) return false;
    if ((message.hwnd != owner && !IsChild(owner, message.hwnd)) || !IsWindowEnabled(owner) ||
        (GetKeyState(VK_CONTROL) & 0x8000) || (GetKeyState(VK_MENU) & 0x8000)) return false;
    if (message.lParam & (1L << 30)) return true;
    if (message.wParam == VK_RETURN) {
        DispatchMessageW(&message);
    } else {
        SetFocus(list);
        if (ListView_GetItemCount(list)) {
            const int row = std::max(0, ListView_GetNextItem(list, -1, LVNI_SELECTED));
            ListView_SetItemState(list, row, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
            ListView_EnsureVisible(list, row, FALSE);
        }
    }
    return true;
}

} // namespace fw3::transfer
