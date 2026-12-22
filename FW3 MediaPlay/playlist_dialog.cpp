#include "playlist_dialog.hpp"

#include <algorithm>
#include <climits>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace fw3::media {
namespace {

constexpr UINT search_finished = WM_APP;
constexpr UINT pause_search = WM_APP + 1;
constexpr UINT list_appended = WM_APP + 2;
constexpr UINT list_replaced = WM_APP + 3;
constexpr size_t immediate_search_limit = 4096;

struct PlaylistDialog {
    ui::DialogAppearance appearance;
    size_t count;
    const size_t& current;
    HWND& handle;
    const PlaylistPath& path;
    const PlaylistEdit& edit;
    const PlaylistAdd& add;
    size_t selected;
    std::wstring query{};
    std::vector<size_t> matches{};
    bool changing{};
    bool replaced{};
    std::wstring pendingQuery{};
    std::vector<size_t> pendingMatches{};
    bool searching{};
    bool searchFailed{};
    WPARAM searchGeneration{};
    std::jthread searchWorker{};

    [[nodiscard]] int rows() const noexcept {
        return static_cast<int>(query.empty() ? count : matches.size());
    }

    [[nodiscard]] std::optional<size_t> index(int row) const noexcept {
        if (row < 0 || row >= rows()) return {};
        return query.empty() ? static_cast<size_t>(row) : matches[static_cast<size_t>(row)];
    }

    void stop_search() {
        if (!searchWorker.joinable()) return;
        searchWorker.request_stop();
        searchWorker.join();
    }
};

std::wstring_view filename(std::wstring_view path) noexcept {
    const auto slash = path.find_last_of(L"\\/");
    return slash == path.npos ? path : path.substr(slash + 1);
}

void update_selection(HWND window, HWND list, PlaylistDialog& dialog) {
    const auto row = ListView_GetNextItem(list, -1, LVNI_SELECTED);
    const auto index = dialog.index(row);
    if (index) dialog.selected = *index;
    const HWND pathField = GetDlgItem(window, IDC_PLAYLIST_PATH);
    const auto path = index ? dialog.path(*index) : std::wstring_view{};
    SetWindowTextW(pathField, path.empty() ? L"" : path.data());
    SendMessageW(pathField, EM_SETSEL, path.size(), path.size());
    SendMessageW(pathField, EM_SCROLLCARET, 0, 0);
    SetDlgItemTextW(window, IDC_PLAYLIST_STATUS,
                   dialog.searching ? L"검색 중…" : index ? L"" : L"일치하는 파일 없음");
    EnableWindow(GetDlgItem(window, IDOK), !dialog.searching && index.has_value());
    EnableWindow(GetDlgItem(window, IDC_PLAYLIST_REMOVE), !dialog.searching && index && *index != dialog.current);
    EnableWindow(GetDlgItem(window, IDC_PLAYLIST_UP), !dialog.searching && row > 0);
    EnableWindow(GetDlgItem(window, IDC_PLAYLIST_DOWN), !dialog.searching && row >= 0 && row + 1 < dialog.rows());
}

void select_row(HWND list, int row) noexcept {
    const auto previous = ListView_GetNextItem(list, -1, LVNI_SELECTED);
    if (previous >= 0 && row != previous) ListView_SetItemState(list, previous, 0, LVIS_SELECTED | LVIS_FOCUSED);
    if (row >= 0) {
        ListView_SetItemState(list, row, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        ListView_EnsureVisible(list, row, FALSE);
    }
}

bool apply_list(HWND window, HWND list, PlaylistDialog& dialog, int fallback = 0) noexcept {
    auto row = static_cast<int>(dialog.selected);
    if (!dialog.query.empty()) {
        const auto found = std::lower_bound(dialog.matches.begin(), dialog.matches.end(), dialog.selected);
        row = found != dialog.matches.end() && *found == dialog.selected
            ? static_cast<int>(found - dialog.matches.begin()) : fallback;
    }

    dialog.changing = true;
    ListView_SetItemCountEx(list, dialog.rows(), LVSICF_NOINVALIDATEALL | LVSICF_NOSCROLL);
    select_row(list, std::min(row, dialog.rows() - 1));
    dialog.changing = false;
    InvalidateRect(list, nullptr, FALSE);
    update_selection(window, list, dialog);
    return ListView_GetItemCount(list) == dialog.rows();
}

void scan_matches(const PlaylistDialog& dialog, const std::wstring& query, std::vector<size_t>& matches,
                  size_t first = 0, std::stop_token stop = {}) {
    for (size_t index = first; index < dialog.count; ++index) {
        if (index % 64 == 0 && stop.stop_requested()) return;
        const auto path = dialog.path(index);
        if (!path.empty() && FindNLSStringEx(LOCALE_NAME_USER_DEFAULT, FIND_FROMSTART | NORM_IGNORECASE,
            path.data(), static_cast<int>(path.size()), query.c_str(), -1, nullptr, nullptr, nullptr, 0) >= 0)
            matches.push_back(index);
    }
}

bool apply_search(HWND window, HWND list, PlaylistDialog& dialog) {
    dialog.query.swap(dialog.pendingQuery);
    dialog.matches.swap(dialog.pendingMatches);
    dialog.searching = false;
    return apply_list(window, list, dialog);
}

bool start_search(HWND window, HWND list, PlaylistDialog& dialog) {
    const auto generation = ++dialog.searchGeneration;
    dialog.pendingMatches.clear();
    if (dialog.pendingQuery.empty()) return apply_search(window, list, dialog);
    if (dialog.count <= immediate_search_limit) {
        scan_matches(dialog, dialog.pendingQuery, dialog.pendingMatches);
        return apply_search(window, list, dialog);
    }
    dialog.searchFailed = false;
    dialog.searchWorker = std::jthread([&dialog, window, generation](std::stop_token stop) {
        try { scan_matches(dialog, dialog.pendingQuery, dialog.pendingMatches, 0, stop); }
        catch (...) { dialog.searchFailed = true; }
        if (!stop.stop_requested()) PostMessageW(window, search_finished, generation, 0);
    });
    if (!dialog.searching) {
        dialog.searching = true;
        update_selection(window, list, dialog);
    }
    return true;
}

LRESULT CALLBACK list_keys(HWND list, UINT message, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR) {
    if (message == WM_KEYDOWN && wp == VK_DELETE) {
        if (!(lp & (1L << 30))) SendMessageW(GetParent(list), WM_COMMAND, IDC_PLAYLIST_REMOVE, 0);
        return 0;
    }
    if (message == WM_KEYDOWN && (wp == VK_UP || wp == VK_DOWN) && GetKeyState(VK_CONTROL) < 0) {
        SendMessageW(GetParent(list), WM_COMMAND, wp == VK_UP ? IDC_PLAYLIST_UP : IDC_PLAYLIST_DOWN, 0);
        return 0;
    }
    if (message == WM_NCDESTROY) RemoveWindowSubclass(list, list_keys, id);
    return DefSubclassProc(list, message, wp, lp);
}

LRESULT CALLBACK search_keys(HWND edit, UINT message, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR) {
    if ((message == WM_GETDLGCODE || message == WM_KEYDOWN) && wp == VK_DOWN) {
        const HWND list = GetDlgItem(GetParent(edit), IDC_PLAYLIST_FILES);
        if (ListView_GetItemCount(list) > 0) {
            if (message == WM_GETDLGCODE) return DefSubclassProc(edit, message, wp, lp) | DLGC_WANTARROWS;
            SetFocus(list);
            return 0;
        }
    }
    if (message == WM_NCDESTROY) RemoveWindowSubclass(edit, search_keys, id);
    return DefSubclassProc(edit, message, wp, lp);
}

INT_PTR CALLBACK playlist_dialog(HWND window, UINT message, WPARAM wp, LPARAM lp) {
    if (message == WM_INITDIALOG) {
        auto& dialog = *reinterpret_cast<PlaylistDialog*>(lp);
        dialog.handle = window;
        SetWindowLongPtrW(window, DWLP_USER, lp);
        const auto dpi = GetDpiForWindow(window);
        dialog.appearance.apply(window, dpi);
        (void)ui::style_button(GetDlgItem(window, IDOK), ui::Button::primary);
        for (const int id : {IDCANCEL, IDC_PLAYLIST_ADD, IDC_PLAYLIST_REMOVE, IDC_PLAYLIST_UP, IDC_PLAYLIST_DOWN})
            (void)ui::style_button(GetDlgItem(window, id), ui::Button::secondary);
        ui::add_tooltip(GetDlgItem(window, IDC_PLAYLIST_UP), L"위로 이동 (Ctrl+↑)");
        ui::add_tooltip(GetDlgItem(window, IDC_PLAYLIST_DOWN), L"아래로 이동 (Ctrl+↓)");
        const HWND list = GetDlgItem(window, IDC_PLAYLIST_FILES);
        (void)ui::style_list(dialog.appearance.core, list);
        ListView_SetExtendedListViewStyle(list, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_LABELTIP);
        SendMessageW(list, CCM_SETUNICODEFORMAT, TRUE, 0);
        RECT area{};
        GetClientRect(list, &area);
        LVCOLUMNW column{};
        column.mask = LVCF_WIDTH;
        column.cx = std::max(1L, area.right - (dialog.appearance.core.high_contrast() ? GetSystemMetricsForDpi(SM_CXVSCROLL, dpi) : 0));
        if (ListView_InsertColumn(list, 0, &column) < 0 || !apply_list(window, list, dialog)) {
            EndDialog(window, IDCANCEL);
            return TRUE;
        }
        SetWindowSubclass(GetDlgItem(window, IDC_PLAYLIST_SEARCH), search_keys, 1, 0);
        SetWindowSubclass(list, list_keys, 1, 0);
        SendMessageW(window, DM_SETDEFID, IDOK, 0);
        SetFocus(list);
        return FALSE;
    }
    const auto state = reinterpret_cast<PlaylistDialog*>(GetWindowLongPtrW(window, DWLP_USER));
    if (!state) return FALSE;
    if (message == WM_NCDESTROY) {
        state->stop_search();
        state->handle = nullptr;
        return FALSE;
    }
    if (message == list_replaced) {
        state->replaced = true;
        state->stop_search();
        EndDialog(window, IDCANCEL);
        return TRUE;
    }
    if (state->replaced) return FALSE;
    if (message == WM_DRAWITEM)
        return ui::draw_button(state->appearance.core, *reinterpret_cast<const DRAWITEMSTRUCT*>(lp));
    if (message == pause_search) {
        // An already posted completion can outlive the worker we just joined.
        ++state->searchGeneration;
        state->stop_search();
        return TRUE;
    }
    if (message != playlist_current_changed && message != WM_NOTIFY && message != WM_COMMAND &&
        message != search_finished && message != list_appended) return FALSE;
    const HWND list = GetDlgItem(window, IDC_PLAYLIST_FILES);
    if (message == list_appended) {
        try {
            if (wp > INT_MAX) {
                EndDialog(window, IDCANCEL);
            } else {
                const auto first = std::exchange(state->count, static_cast<size_t>(wp));
                const bool rescan = !state->query.empty() && state->count - first > immediate_search_limit;
                if (state->searching || rescan) {
                    if (!state->searching) state->pendingQuery = state->query;
                    if (!start_search(window, list, *state)) EndDialog(window, IDCANCEL);
                } else {
                    if (!state->query.empty()) scan_matches(*state, state->query, state->matches, first);
                    if (!apply_list(window, list, *state)) EndDialog(window, IDCANCEL);
                }
            }
        } catch (...) { EndDialog(window, IDCANCEL); }
        return TRUE;
    }
    if (message == search_finished) {
        if (state->searching && wp == state->searchGeneration) {
            state->searchWorker.join();
            if (state->searchFailed || !apply_search(window, list, *state)) EndDialog(window, IDCANCEL);
        }
        return TRUE;
    }
    if (message == playlist_current_changed) {
        const auto index = state->index(ListView_GetNextItem(list, -1, LVNI_SELECTED));
        EnableWindow(GetDlgItem(window, IDC_PLAYLIST_REMOVE), !state->searching && index && *index != state->current);
        return TRUE;
    }
    if (message == WM_NOTIFY) {
        const auto& notice = *reinterpret_cast<const NMHDR*>(lp);
        if (notice.hwndFrom != list) return FALSE;
        if (notice.code == LVN_GETDISPINFOW) {
            auto& item = reinterpret_cast<NMLVDISPINFOW*>(lp)->item;
            if ((item.mask & LVIF_TEXT) && item.pszText && item.cchTextMax > 0) {
                const auto index = state->index(item.iItem);
                const auto text = index ? filename(state->path(*index)) : std::wstring_view{};
                const auto length = std::min(text.size(), static_cast<size_t>(item.cchTextMax - 1));
                if (length) std::copy_n(text.data(), length, item.pszText);
                item.pszText[length] = L'\0';
            }
            return TRUE;
        }
        if (notice.code == LVN_ODFINDITEMW) {
            const auto& find = *reinterpret_cast<const NMLVFINDITEMW*>(lp);
            int match = -1;
            if ((find.lvfi.flags & LVFI_STRING) && find.lvfi.psz && state->rows() > 0) {
                const auto start = std::clamp(find.iStart, 0, state->rows());
                const auto limit = find.lvfi.flags & LVFI_WRAP ? state->rows() : state->rows() - start;
                for (int offset = 0; offset < limit; ++offset) {
                    const auto row = static_cast<int>((static_cast<size_t>(start) + offset) % state->rows());
                    const auto text = filename(state->path(*state->index(row)));
                    if (!text.empty() && FindNLSStringEx(LOCALE_NAME_USER_DEFAULT, FIND_STARTSWITH | NORM_IGNORECASE,
                        text.data(), static_cast<int>(text.size()), find.lvfi.psz, -1, nullptr, nullptr, nullptr, 0) >= 0) {
                        match = row;
                        break;
                    }
                }
            }
            SetWindowLongPtrW(window, DWLP_MSGRESULT, match);
            return TRUE;
        }
        if (notice.code == LVN_ITEMCHANGED && !state->changing) {
            const auto& item = *reinterpret_cast<const NMLISTVIEW*>(lp);
            if ((item.uNewState ^ item.uOldState) & LVIS_SELECTED) update_selection(window, list, *state);
        } else if (notice.code == NM_DBLCLK && !state->searching) {
            const auto clicked = reinterpret_cast<const NMITEMACTIVATE*>(lp)->iItem;
            if (const auto index = state->index(clicked)) {
                state->selected = *index;
                EndDialog(window, IDOK);
            }
        }
        return FALSE;
    }

    const auto command = LOWORD(wp);
    if (command == IDCANCEL) {
        state->stop_search();
        EndDialog(window, IDCANCEL);
        return TRUE;
    }
    if (command == IDC_PLAYLIST_ADD) {
        try { state->add(window); }
        catch (...) { EndDialog(window, IDCANCEL); }
        return TRUE;
    }
    if (command == IDC_PLAYLIST_SEARCH && HIWORD(wp) == EN_CHANGE) {
        try {
            state->stop_search();
            const HWND edit = GetDlgItem(window, IDC_PLAYLIST_SEARCH);
            auto& query = state->pendingQuery;
            query.resize(static_cast<size_t>(GetWindowTextLengthW(edit)) + 1);
            const auto copied = GetWindowTextW(edit, query.data(), static_cast<int>(query.size()));
            query.resize(static_cast<size_t>(copied));
            if (!start_search(window, list, *state)) EndDialog(window, IDCANCEL);
        } catch (...) { EndDialog(window, IDCANCEL); }
        return TRUE;
    }
    if (command != IDOK && command != IDC_PLAYLIST_REMOVE && command != IDC_PLAYLIST_UP && command != IDC_PLAYLIST_DOWN)
        return FALSE;
    if (state->searching) return TRUE;
    const auto row = ListView_GetNextItem(list, -1, LVNI_SELECTED);
    const auto index = state->index(row);
    if (!index) return TRUE;
    if (command == IDOK) {
        state->selected = *index;
        EndDialog(window, IDOK);
    } else if (command == IDC_PLAYLIST_REMOVE) {
        if (state->edit(*index, std::nullopt)) {
            --state->count;
            state->selected = std::min(*index, state->count - 1);
            if (!state->query.empty()) {
                state->matches.erase(state->matches.begin() + row);
                for (auto match = state->matches.begin() + row; match != state->matches.end(); ++match) --*match;
            }
            if (!apply_list(window, list, *state, row)) EndDialog(window, IDCANCEL);
            else SetFocus(list);
        }
    } else {
        const auto neighbor = row + (command == IDC_PLAYLIST_UP ? -1 : 1);
        const auto other = state->index(neighbor);
        if (other && state->edit(*index, *other)) {
            state->changing = true;
            select_row(list, neighbor);
            state->changing = false;
            ListView_RedrawItems(list, std::min(row, neighbor), std::max(row, neighbor));
            update_selection(window, list, *state);
            SetFocus(list);
        }
    }
    return TRUE;
}

}

void close_playlist_for_update(HWND dialog) noexcept {
    if (dialog) SendMessageW(dialog, list_replaced, 0, 0);
}

void prepare_playlist_append(HWND dialog) noexcept {
    if (dialog) SendMessageW(dialog, pause_search, 0, 0);
}

void notify_playlist_append(HWND dialog, size_t count) noexcept {
    if (dialog) SendMessageW(dialog, list_appended, count, 0);
}

std::optional<size_t> choose_playlist_item(HWND owner, HINSTANCE instance, ui::Theme theme,
                                          size_t count, const size_t& current, HWND& dialogHandle,
                                          const PlaylistPath& path, const PlaylistEdit& edit, const PlaylistAdd& add) {
    const INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_LISTVIEW_CLASSES};
    if (current >= count || count > INT_MAX || !InitCommonControlsEx(&controls)) return {};
    PlaylistDialog dialog{ui::DialogAppearance(theme), count, current, dialogHandle, path, edit, add, current};
    if (DialogBoxParamW(instance, MAKEINTRESOURCEW(IDD_PLAYLIST), owner, playlist_dialog,
                        reinterpret_cast<LPARAM>(&dialog)) != IDOK || dialog.replaced) return {};
    return dialog.selected;
}

}
