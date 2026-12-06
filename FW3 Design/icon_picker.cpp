#include "icon_picker.hpp"
#include "icons.hpp"
#include "resource.h"

#include <algorithm>
#include <string>
#include <vector>

namespace fw3::design {
namespace {
constexpr UINT resizeImages = WM_APP + 1;
constexpr const wchar_t* categoryNames[]{L"파일·저장", L"탐색·화면", L"편집·도형", L"이미지·색상",
    L"문서·텍스트", L"미디어", L"메일·연락처", L"시스템·상태"};
static_assert(std::size(categoryNames) == static_cast<std::size_t>(IconCategory::count));

struct Picker {
    ui::DialogAppearance appearance;
    ui::ToolIcon initial;
    std::optional<ui::ToolIcon> result;
    HIMAGELIST images{};

    ~Picker() { if (images) ImageList_Destroy(images); }
};

std::optional<ui::ToolIcon> selection(HWND list) {
    LVITEMW item{};
    item.mask = LVIF_PARAM;
    item.iItem = ListView_GetNextItem(list, -1, LVNI_SELECTED);
    if (item.iItem < 0 || !ListView_GetItem(list, &item)) return {};
    return static_cast<ui::ToolIcon>(item.lParam);
}

void update_images(HWND list, Picker& picker) {
    std::vector<ui::ToolIcon> icons;
    icons.reserve(icon_catalog().size());
    for (const auto& icon : icon_catalog()) icons.push_back(icon.icon);
    auto images = ui::make_tool_images(list, picker.appearance.core, icons, ui::metrics::toolbarButton);
    ListView_SetImageList(list, images, LVSIL_SMALL);
    if (picker.images) ImageList_Destroy(picker.images);
    picker.images = images;
}

void layout(HWND dialog, const ui::Context& context) {
    RECT area{}, base{0, 0, 350, 270};
    GetClientRect(dialog, &area);
    MapDialogRect(dialog, &base);
    const auto dx = area.right - base.right, dy = area.bottom - base.bottom;
    const auto place = [&](int id, RECT rect, bool right = false, bool bottom = false, bool grow = false) {
        MapDialogRect(dialog, &rect);
        if (right) OffsetRect(&rect, dx, 0);
        else rect.right += dx;
        if (bottom) OffsetRect(&rect, 0, dy);
        else if (grow) rect.bottom += dy;
        ui::place(GetDlgItem(dialog, id), rect);
    };
    place(IDC_ICON_QUERY, {12, 25, 228, 41});
    place(IDC_ICON_CATEGORY_LABEL, {236, 10, 338, 22}, true);
    place(IDC_ICON_CATEGORY, {236, 25, 338, 165}, true);
    place(IDC_ICON_LIST, {12, 52, 338, 230}, false, false, true);
    place(IDC_ICON_RESULT, {12, 242, 202, 256}, false, true);
    place(IDOK, {224, 240, 278, 257}, true, true);
    place(IDCANCEL, {284, 240, 338, 257}, true, true);
    const auto list = GetDlgItem(dialog, IDC_ICON_LIST);
    GetClientRect(list, &area);
    const int category = context.px(108);
    const int remaining = std::max(0, static_cast<int>(area.right) - category);
    ListView_SetColumnWidth(list, 0, remaining / 2);
    ListView_SetColumnWidth(list, 1, remaining - remaining / 2);
    ListView_SetColumnWidth(list, 2, category);
}

void filter_icons(HWND dialog, ui::ToolIcon preferred) {
    wchar_t text[121]{};
    GetDlgItemTextW(dialog, IDC_ICON_QUERY, text, ARRAYSIZE(text));
    std::wstring_view query(text);
    const auto start = query.find_first_not_of(L" \t");
    query = start == std::wstring_view::npos ? std::wstring_view{} :
            query.substr(start, query.find_last_not_of(L" \t") - start + 1);
    const auto matches = [query](std::wstring_view value) {
        return query.empty() || FindNLSStringEx(LOCALE_NAME_INVARIANT, FIND_FROMSTART | NORM_IGNORECASE,
            value.data(), static_cast<int>(value.size()), query.data(), static_cast<int>(query.size()),
            nullptr, nullptr, nullptr, 0) >= 0;
    };
    const auto list = GetDlgItem(dialog, IDC_ICON_LIST);
    const auto category = SendDlgItemMessageW(dialog, IDC_ICON_CATEGORY, CB_GETCURSEL, 0, 0);
    SendMessageW(list, WM_SETREDRAW, FALSE, 0);
    ListView_DeleteAllItems(list);
    int index = 0, selected = 0;
    for (const auto& icon : icon_catalog()) {
        if (icon.icon == ui::ToolIcon::none ||
            (category > 0 && category - 1 != static_cast<int>(icon.category)) ||
            (!matches(icon.key) && !matches(icon.label))) continue;
        LVITEMW item{};
        item.mask = LVIF_TEXT | LVIF_IMAGE | LVIF_PARAM;
        item.iItem = index;
        item.pszText = const_cast<wchar_t*>(icon.label);
        item.iImage = static_cast<int>(icon.icon);
        item.lParam = static_cast<LPARAM>(icon.icon);
        if (ListView_InsertItem(list, &item) < 0) continue;
        ListView_SetItemText(list, index, 1, const_cast<wchar_t*>(icon.key.data()));
        ListView_SetItemText(list, index, 2, const_cast<wchar_t*>(categoryNames[static_cast<int>(icon.category)]));
        if (icon.icon == preferred) selected = index;
        ++index;
    }
    if (index > 0) {
        ListView_SetItemState(list, selected, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        ListView_EnsureVisible(list, selected, FALSE);
    }
    SendMessageW(list, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(list, nullptr, TRUE);
    EnableWindow(GetDlgItem(dialog, IDOK), index > 0);
    SetDlgItemTextW(dialog, IDC_ICON_RESULT, index ? (std::to_wstring(index) + L"개 아이콘").c_str() : L"검색 결과 없음");
}

LRESULT CALLBACK query_proc(HWND edit, UINT message, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR) {
    if (message == WM_KEYDOWN && wp == VK_DOWN) {
        SetFocus(GetDlgItem(GetParent(edit), IDC_ICON_LIST));
        return 0;
    }
    if (message == WM_NCDESTROY) RemoveWindowSubclass(edit, query_proc, id);
    return DefSubclassProc(edit, message, wp, lp);
}

INT_PTR CALLBACK picker_proc(HWND dialog, UINT message, WPARAM wp, LPARAM lp) {
    auto* picker = reinterpret_cast<Picker*>(GetWindowLongPtrW(dialog, DWLP_USER));
    if (message == WM_INITDIALOG) {
        picker = reinterpret_cast<Picker*>(lp);
        SetWindowLongPtrW(dialog, DWLP_USER, lp);
        picker->appearance.apply(dialog, GetDpiForWindow(dialog));
        const auto query = GetDlgItem(dialog, IDC_ICON_QUERY);
        SendMessageW(query, EM_SETLIMITTEXT, 120, 0);
        SetWindowSubclass(query, query_proc, 1, 0);
        const auto list = GetDlgItem(dialog, IDC_ICON_LIST);
        ListView_SetExtendedListViewStyle(list, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_LABELTIP);
        const wchar_t* columns[]{L"아이콘 이름", L"영문 키", L"분류"};
        for (int i = 0; i < static_cast<int>(std::size(columns)); ++i) {
            LVCOLUMNW column{LVCF_WIDTH | LVCF_TEXT};
            column.cx = 1;
            column.pszText = const_cast<wchar_t*>(columns[i]);
            ListView_InsertColumn(list, i, &column);
        }
        SendDlgItemMessageW(dialog, IDC_ICON_CATEGORY, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"전체"));
        for (const auto label : categoryNames)
            SendDlgItemMessageW(dialog, IDC_ICON_CATEGORY, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label));
        SendDlgItemMessageW(dialog, IDC_ICON_CATEGORY, CB_SETCURSEL, 0, 0);
        (void)ui::style_list(picker->appearance.core, list);
        update_images(list, *picker);
        filter_icons(dialog, picker->initial);
        layout(dialog, picker->appearance.core);
        return TRUE;
    }
    if (!picker) return FALSE;
    const auto list = GetDlgItem(dialog, IDC_ICON_LIST);
    switch (message) {
    case WM_GETMINMAXINFO: {
        RECT minimum{0, 0, 350, 270};
        MapDialogRect(dialog, &minimum);
        AdjustWindowRectExForDpi(&minimum, static_cast<DWORD>(GetWindowLongPtrW(dialog, GWL_STYLE)), FALSE,
            static_cast<DWORD>(GetWindowLongPtrW(dialog, GWL_EXSTYLE)), GetDpiForWindow(dialog));
        reinterpret_cast<MINMAXINFO*>(lp)->ptMinTrackSize =
            {minimum.right - minimum.left, minimum.bottom - minimum.top};
        return TRUE;
    }
    case WM_SIZE:
        if (wp != SIZE_MINIMIZED) layout(dialog, picker->appearance.core);
        return TRUE;
    case WM_DPICHANGED:
        PostMessageW(dialog, resizeImages, 0, 0);
        break;
    case resizeImages:
        update_images(list, *picker);
        layout(dialog, picker->appearance.core);
        return TRUE;
    case WM_COMMAND:
        if (LOWORD(wp) == IDCANCEL) { EndDialog(dialog, IDCANCEL); return TRUE; }
        if ((LOWORD(wp) == IDC_ICON_QUERY && HIWORD(wp) == EN_CHANGE) ||
            (LOWORD(wp) == IDC_ICON_CATEGORY && HIWORD(wp) == CBN_SELCHANGE)) {
            filter_icons(dialog, selection(list).value_or(picker->initial));
            layout(dialog, picker->appearance.core);
            return TRUE;
        }
        if (LOWORD(wp) == IDOK) {
            picker->result = selection(list);
            if (picker->result) EndDialog(dialog, IDOK);
            return TRUE;
        }
        break;
    case WM_NOTIFY: {
        const auto* notice = reinterpret_cast<const NMHDR*>(lp);
        if (notice->hwndFrom == list && (notice->code == NM_RETURN ||
            (notice->code == NM_DBLCLK && reinterpret_cast<const NMITEMACTIVATE*>(lp)->iItem >= 0))) {
            SendMessageW(dialog, WM_COMMAND, IDOK, 0);
            return TRUE;
        }
        break;
    }
    }
    return FALSE;
}
} // namespace

std::optional<ui::ToolIcon> pick_icon(HINSTANCE instance, HWND owner, ui::Theme theme, ui::ToolIcon initial) {
    Picker picker{ui::DialogAppearance(theme), initial, {}};
    if (DialogBoxParamW(instance, MAKEINTRESOURCEW(IDD_ICONS), owner, picker_proc,
                        reinterpret_cast<LPARAM>(&picker)) != IDOK) return {};
    return picker.result;
}
} // namespace fw3::design
