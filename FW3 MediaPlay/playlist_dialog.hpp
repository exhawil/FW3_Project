#pragma once

#define IDD_PLAYLIST 400
#define IDC_PLAYLIST_FILES 401
#define IDC_PLAYLIST_PATH 402
#define IDC_PLAYLIST_SEARCH 403
#define IDC_PLAYLIST_STATUS 404
#define IDC_PLAYLIST_REMOVE 405
#define IDC_PLAYLIST_UP 406
#define IDC_PLAYLIST_DOWN 407
#define IDC_PLAYLIST_ADD 408

#ifndef RC_INVOKED
#include "Fw3Ui.hpp"

#include <functional>
#include <optional>
#include <string_view>

namespace fw3::media {

inline constexpr UINT playlist_current_changed = WM_APP + 13;
using PlaylistEdit = std::function<bool(size_t index, std::optional<size_t> swapWith)>;
using PlaylistPath = std::function<std::wstring_view(size_t index)>;
using PlaylistAdd = std::function<void(HWND owner)>;
std::optional<size_t> choose_playlist_item(HWND owner, HINSTANCE instance, ui::Theme theme,
                                          size_t count, const size_t& current, HWND& dialogHandle,
                                          const PlaylistPath& path, const PlaylistEdit& edit, const PlaylistAdd& add);
// Stop reads through PlaylistPath before the caller changes the playlist.
void close_playlist_for_update(HWND dialog) noexcept;
// Stop background reads before appending and refresh the same dialog afterward.
void prepare_playlist_append(HWND dialog) noexcept;
void notify_playlist_append(HWND dialog, size_t count) noexcept;

}
#endif
