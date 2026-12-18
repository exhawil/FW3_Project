#include "layer_picker.hpp"
#include "resource.h"

#include <algorithm>

namespace fw3::design {
namespace {
constexpr UINT resizeList = WM_APP + 1;

struct Picker {
    ui::DialogAppearance appearance;
    const Document& doc;
    std::vector<int> visible;
    std::vector<int> hidden;
    int primary = -1;
    LayerSelection result;
    HIMAGELIST images{};
    bool updating{};
    bool cleared{};
    std::vector<unsigned> selectedAt;
    unsigned sequence{};

    ~Picker() { if (images) ImageList_Destroy(images); }
};

std::vector<int> selected_layers(HWND list, const Picker& picker) {
    auto indices = picker.hidden;
    indices.reserve(indices.size() + ListView_GetSelectedCount(list));
    for (int row = ListView_GetNextItem(list, -1, LVNI_SELECTED); row >= 0;
         row = ListView_GetNextItem(list, row, LVNI_SELECTED)) {
        indices.push_back(picker.visible[row]);
    }
    return indices;
}

void update_status(HWND dialog, const Picker& picker) {
    if (picker.updating) return;
    const auto count = ListView_GetSelectedCount(GetDlgItem(dialog, IDC_LAYER_LIST)) + picker.hidden.size();
    const bool hasDefault = !picker.cleared && !picker.visible.empty();
    EnableWindow(GetDlgItem(dialog, IDOK), count > 0 || picker.cleared || hasDefault);
    EnableWindow(GetDlgItem(dialog, IDC_LAYER_EDIT), count == 1 || (count == 0 && hasDefault));
    EnableWindow(GetDlgItem(dialog, IDC_LAYER_CLEAR), count > 0);
    auto info = std::to_wstring(picker.visible.size()) + L"개 검색 결과 · " + std::to_wstring(count) + L"개 선택";
    if (!picker.hidden.empty()) info += L" · 검색 결과 밖 " + std::to_wstring(picker.hidden.size()) + L"개 포함";
    SetDlgItemTextW(dialog, IDC_LAYER_STATUS, info.c_str());
}

void filter(HWND dialog, Picker& picker, std::vector<int> selection) {
    wchar_t query[maxLabelLength + 1]{};
    GetDlgItemTextW(dialog, IDC_LAYER_QUERY, query, ARRAYSIZE(query));
    std::ranges::sort(selection, std::greater<>{});
    const auto list = GetDlgItem(dialog, IDC_LAYER_LIST);
    picker.updating = true;
    SendMessageW(list, WM_SETREDRAW, FALSE, 0);
    ListView_SetItemState(list, -1, 0, LVIS_SELECTED);
    const int previousFocus = ListView_GetNextItem(list, -1, LVNI_FOCUSED);
    if (previousFocus >= 0) ListView_SetItemState(list, previousFocus, 0, LVIS_FOCUSED);
    picker.visible = find_layers(picker.doc, query);
    picker.hidden.clear();
    std::ranges::set_difference(selection, picker.visible, std::back_inserter(picker.hidden), std::greater<>{});
    ListView_SetItemCount(list, static_cast<int>(picker.visible.size()));
    int focused = -1, firstSelected = -1;
    for (int row = 0; row < static_cast<int>(picker.visible.size()); ++row) {
        if (!std::ranges::binary_search(selection, picker.visible[row], std::greater<>{})) continue;
        ListView_SetItemState(list, row, LVIS_SELECTED, LVIS_SELECTED);
        if (firstSelected < 0) firstSelected = row;
        if (picker.visible[row] == picker.primary) focused = row;
    }
    if (!picker.visible.empty()) {
        if (focused < 0) focused = std::max(0, firstSelected);
        ListView_SetItemState(list, focused, LVIS_FOCUSED, LVIS_FOCUSED);
        ListView_SetSelectionMark(list, focused);
        ListView_EnsureVisible(list, focused, FALSE);
    }
    SendMessageW(list, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(list, nullptr, TRUE);
    picker.updating = false;
    update_status(dialog, picker);
}

void update_columns(HWND list, const ui::Context& context) {
    RECT area{};
    GetClientRect(list, &area);
    const int number = context.px(56), type = context.px(96);
    const int remaining = std::max(0, static_cast<int>(area.right) - number - type);
    ListView_SetColumnWidth(list, 0, remaining / 2);
    ListView_SetColumnWidth(list, 1, remaining - remaining / 2);
    ListView_SetColumnWidth(list, 2, type);
    ListView_SetColumnWidth(list, 3, number);
}

void update_images(HWND list, Picker& picker) {
    using Icon = ui::ToolIcon;
    constexpr Icon icons[]{Icon::shapeLine, Icon::shapeTriangle, Icon::shapeSquare, Icon::ellipseSelect,
                           Icon::layerMerge, Icon::star, Icon::elbowArrow};
    const auto& context = picker.appearance.core;
    auto images = ui::make_tool_images(list, context, icons, ui::metrics::toolbarButton);
    ListView_SetImageList(list, images, LVSIL_SMALL);
    if (picker.images) ImageList_Destroy(picker.images);
    picker.images = images;
}

void layout(HWND dialog, const ui::Context& context) {
    RECT area{}, base{0, 0, 300, 278};
    GetClientRect(dialog, &area);
    MapDialogRect(dialog, &base);
    const auto dx = area.right - base.right, dy = area.bottom - base.bottom;
    const auto place = [&](int id, RECT rect, bool dockRight, bool dockBottom, bool growDown = false) {
        MapDialogRect(dialog, &rect);
        if (dockRight) OffsetRect(&rect, dx, 0);
        else rect.right += dx;
        if (dockBottom) OffsetRect(&rect, 0, dy);
        else if (growDown) rect.bottom += dy;
        ui::place(GetDlgItem(dialog, id), rect);
    };
    place(IDC_LAYER_QUERY, {12, 25, 225, 41}, false, false);
    place(IDC_LAYER_CLEAR, {233, 25, 287, 41}, true, false);
    place(IDC_LAYER_LIST, {12, 61, 288, 225}, false, false, true);
    place(IDC_LAYER_STATUS, {12, 230, 288, 243}, false, true);
    place(IDC_LAYER_EDIT, {111, 249, 165, 266}, true, true);
    place(IDOK, {172, 249, 226, 266}, true, true);
    place(IDCANCEL, {233, 249, 287, 266}, true, true);
    update_columns(GetDlgItem(dialog, IDC_LAYER_LIST), context);
}

void commit(HWND dialog, Picker& picker, int clicked, bool edit) {
    const auto list = GetDlgItem(dialog, IDC_LAYER_LIST);
    auto indices = clicked < 0 ? selected_layers(list, picker) : std::vector{picker.visible[clicked]};
    const int focus = ListView_GetNextItem(list, -1, LVNI_FOCUSED);
    if (indices.empty() && focus >= 0 && !picker.cleared) indices.push_back(picker.visible[focus]);
    if (edit && indices.size() != 1) return;
    if (indices.empty()) {
        if (picker.cleared) EndDialog(dialog, IDOK);
        return;
    }
    // A virtual list enumerates rows by layer, independent of the user's click order.
    std::stable_sort(indices.begin(), indices.end(), [&](int a, int b) {
        return picker.selectedAt[a] < picker.selectedAt[b];
    });
    int primary = indices.front();
    const int focused = ListView_GetNextItem(list, -1, LVNI_FOCUSED | LVNI_SELECTED);
    if (clicked < 0 && focused >= 0) primary = picker.visible[focused];
    else if (clicked < 0 && std::ranges::find(indices, picker.primary) != indices.end()) primary = picker.primary;
    if (indices.size() > 1 && primary == indices.front() && !picker.doc.shapes[primary].locked) {
        const auto last = std::find_if(indices.rbegin(), indices.rend(), [&](int i) { return !picker.doc.shapes[i].locked; });
        primary = *last;
    }
    std::erase(indices, primary);
    picker.result = {primary, std::move(indices), edit};
    EndDialog(dialog, IDOK);
}

LRESULT CALLBACK query_proc(HWND edit, UINT message, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR) {
    if (message == WM_KEYDOWN && wp == VK_DOWN) {
        SetFocus(GetDlgItem(GetParent(edit), IDC_LAYER_LIST));
        return 0;
    }
    if (message == WM_KEYDOWN && wp == 'A' && GetKeyState(VK_CONTROL) < 0) {
        SendMessageW(edit, EM_SETSEL, 0, -1);
        return 0;
    }
    if (message == WM_NCDESTROY) RemoveWindowSubclass(edit, query_proc, id);
    return DefSubclassProc(edit, message, wp, lp);
}

INT_PTR CALLBACK picker_proc(HWND dialog, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_INITDIALOG) {
        auto& picker = *reinterpret_cast<Picker*>(lp);
        SetWindowLongPtrW(dialog, DWLP_USER, reinterpret_cast<LONG_PTR>(&picker));
        picker.appearance.apply(dialog, GetDpiForWindow(dialog));
        const auto query = GetDlgItem(dialog, IDC_LAYER_QUERY);
        SendMessageW(query, EM_SETLIMITTEXT, maxLabelLength, 0);
        SetWindowSubclass(query, query_proc, 1, 0);
        const auto list = GetDlgItem(dialog, IDC_LAYER_LIST);
        ListView_SetExtendedListViewStyle(list, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_LABELTIP);
        const wchar_t* headings[]{L"객체", L"표시 문구", L"종류", L"번호"};
        for (int i = 0; i < static_cast<int>(std::size(headings)); ++i) {
            LVCOLUMNW column{LVCF_TEXT | LVCF_WIDTH};
            column.cx = 1;
            column.pszText = const_cast<wchar_t*>(headings[i]);
            ListView_InsertColumn(list, i, &column);
        }
        (void)ui::style_list(picker.appearance.core, list);
        update_images(list, picker);
        filter(dialog, picker, std::move(picker.hidden));
        layout(dialog, picker.appearance.core);
        return TRUE;
    }

    auto* picker = reinterpret_cast<Picker*>(GetWindowLongPtrW(dialog, DWLP_USER));
    if (!picker) return FALSE;
    const auto list = GetDlgItem(dialog, IDC_LAYER_LIST);
    switch (msg) {
    case WM_GETMINMAXINFO: {
        RECT minimum{0, 0, 300, 278};
        MapDialogRect(dialog, &minimum);
        AdjustWindowRectExForDpi(&minimum, static_cast<DWORD>(GetWindowLongPtrW(dialog, GWL_STYLE)), FALSE,
            static_cast<DWORD>(GetWindowLongPtrW(dialog, GWL_EXSTYLE)), GetDpiForWindow(dialog));
        auto& size = reinterpret_cast<MINMAXINFO*>(lp)->ptMinTrackSize;
        size = {minimum.right - minimum.left, minimum.bottom - minimum.top};
        return TRUE;
    }
    case WM_SIZE:
        if (wp != SIZE_MINIMIZED) layout(dialog, picker->appearance.core);
        return TRUE;
    case WM_DPICHANGED:
        PostMessageW(dialog, resizeList, 0, 0);
        break;
    case resizeList:
        update_images(list, *picker);
        layout(dialog, picker->appearance.core);
        return TRUE;
    case WM_COMMAND:
        if (LOWORD(wp) == IDCANCEL) { EndDialog(dialog, IDCANCEL); return TRUE; }
        if (LOWORD(wp) == IDC_LAYER_QUERY && HIWORD(wp) == EN_CHANGE) {
            const int focused = ListView_GetNextItem(list, -1, LVNI_FOCUSED | LVNI_SELECTED);
            if (focused >= 0) picker->primary = picker->visible[focused];
            filter(dialog, *picker, selected_layers(list, *picker));
            return TRUE;
        }
        if (LOWORD(wp) == IDC_LAYER_CLEAR) {
            picker->hidden.clear();
            std::ranges::fill(picker->selectedAt, 0u);
            picker->primary = -1;
            picker->cleared = true;
            picker->updating = true;
            ListView_SetItemState(list, -1, 0, LVIS_SELECTED);
            picker->updating = false;
            SetFocus(GetDlgItem(dialog, IDC_LAYER_QUERY));
            update_status(dialog, *picker);
            return TRUE;
        }
        if (LOWORD(wp) == IDOK || LOWORD(wp) == IDC_LAYER_EDIT) {
            commit(dialog, *picker, -1, LOWORD(wp) == IDC_LAYER_EDIT);
            return TRUE;
        }
        break;
    case WM_NOTIFY: {
        const auto* notice = reinterpret_cast<const NMHDR*>(lp);
        if (notice->hwndFrom != list) break;
        switch (notice->code) {
        case LVN_GETDISPINFOW: {
            auto& item = reinterpret_cast<NMLVDISPINFOW*>(lp)->item;
            if (item.iItem < 0 || static_cast<std::size_t>(item.iItem) >= picker->visible.size()) break;
            const int index = picker->visible[item.iItem];
            const auto& shape = picker->doc.shapes[index];
            if (item.mask & LVIF_IMAGE) item.iImage = static_cast<int>(shape.kind);
            if ((item.mask & LVIF_TEXT) && item.pszText && item.cchTextMax > 0) {
                std::wstring text;
                switch (item.iSubItem) {
                case 0: text = layer_title(shape); break;
                case 1: if (shape.text != layer_title(shape)) text = shape.text; break;
                case 2: text = layer_kind_name(shape.kind); break;
                case 3: text = std::to_wstring(index + 1); break;
                }
                for (wchar_t& c : text) if (c == L'\r' || c == L'\n' || c == L'\t') c = L' ';
                wcsncpy_s(item.pszText, item.cchTextMax, text.c_str(), _TRUNCATE);
            }
            return TRUE;
        }
        case LVN_ITEMCHANGED: case LVN_ODSTATECHANGED: {
            if (picker->updating) return TRUE;
            if (notice->code == LVN_ITEMCHANGED) {
                const auto& change = *reinterpret_cast<const NMLISTVIEW*>(lp);
                if (!((change.uOldState ^ change.uNewState) & LVIS_SELECTED)) return TRUE;
                if (change.iItem >= 0 && static_cast<size_t>(change.iItem) < picker->visible.size()) {
                    const int index = picker->visible[change.iItem];
                    picker->selectedAt[index] = (change.uNewState & LVIS_SELECTED) ? ++picker->sequence : 0;
                }
            } else {
                const auto& change = *reinterpret_cast<const NMLVODSTATECHANGE*>(lp);
                if ((change.uOldState ^ change.uNewState) & LVIS_SELECTED) {
                    for (int row = change.iFrom; row <= change.iTo && static_cast<size_t>(row) < picker->visible.size(); ++row) {
                        auto& stamp = picker->selectedAt[picker->visible[row]];
                        if (!(change.uNewState & LVIS_SELECTED)) stamp = 0;
                        else if (!stamp) stamp = ++picker->sequence;
                    }
                }
            }
            update_status(dialog, *picker);
            return TRUE;
        }
        case LVN_KEYDOWN: {
            const auto key = reinterpret_cast<const NMLVKEYDOWN*>(lp)->wVKey;
            if (key == VK_F2) {
                commit(dialog, *picker, -1, true);
                return TRUE;
            }
            if (key == 'F' && GetKeyState(VK_CONTROL) < 0) {
                const auto query = GetDlgItem(dialog, IDC_LAYER_QUERY);
                SetFocus(query);
                SendMessageW(query, EM_SETSEL, 0, -1);
                return TRUE;
            }
            if (key == 'A' && GetKeyState(VK_CONTROL) < 0) {
                picker->updating = true;
                ListView_SetItemState(list, -1, LVIS_SELECTED, LVIS_SELECTED);
                for (const int index : picker->visible)
                    if (!picker->selectedAt[index]) picker->selectedAt[index] = ++picker->sequence;
                picker->updating = false;
                update_status(dialog, *picker);
                return TRUE;
            }
            break;
        }
        case NM_DBLCLK: {
            const int row = reinterpret_cast<const NMITEMACTIVATE*>(lp)->iItem;
            if (row >= 0) commit(dialog, *picker, row, true);
            return TRUE;
        }
        case NM_RETURN: commit(dialog, *picker, -1, false); return TRUE;
        }
        break;
    }
    }
    return FALSE;
}
} // namespace

std::optional<LayerSelection> pick_layers(HINSTANCE instance, HWND owner, ui::Theme theme, const Document& doc,
                                         int primary, std::span<const int> selected) {
    Picker picker{ui::DialogAppearance(theme), doc, {}, {selected.begin(), selected.end()}, primary, {}};
    picker.selectedAt.resize(doc.shapes.size());
    for (const int index : selected) picker.selectedAt[index] = ++picker.sequence;
    if (DialogBoxParamW(instance, MAKEINTRESOURCEW(IDD_LAYERS), owner, picker_proc,
                        reinterpret_cast<LPARAM>(&picker)) != IDOK) return {};
    return std::move(picker.result);
}
} // namespace fw3::design
