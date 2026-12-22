#include "folder_destination.hpp"
#include "mail_window_text.hpp"
#include "mailbox_dialog.h"

#include <stdexcept>
#include <utility>

namespace mail {
namespace {
namespace ui = fw3::ui;

struct Form {
    ui::DialogAppearance appearance;
    const wchar_t* action;
    std::vector<FolderDestination> items;
    std::vector<std::wstring> searchText;
    std::vector<size_t> visible;
    std::optional<size_t> selected;
};

void update_results(HWND dialog,Form& form) {
    const auto list = GetDlgItem(dialog,IDC_MAIL_DESTINATION_LIST);
    auto query = window_text(GetDlgItem(dialog,IDC_MAIL_DESTINATION_SEARCH));
    if (!query.empty()) CharLowerBuffW(query.data(),static_cast<DWORD>(query.size()));

    ListView_SetItemState(list,-1,0,LVIS_SELECTED | LVIS_FOCUSED);
    form.visible.clear();
    for (size_t i = 0; i < form.searchText.size(); ++i)
        if (form.searchText[i].find(query) != std::wstring::npos) form.visible.push_back(i);
    ListView_SetItemCount(list,static_cast<int>(form.visible.size()));
    if (!form.visible.empty()) ListView_EnsureVisible(list,0,FALSE);
    ui::set_tool_button_enabled(GetDlgItem(dialog,IDOK),false);
}

void initialize(HWND dialog,Form& form) {
    SetWindowLongPtrW(dialog,DWLP_USER,reinterpret_cast<LONG_PTR>(&form));
    form.appearance.apply(dialog,GetDpiForWindow(dialog));
    const auto& core = form.appearance.core;
    const auto edit = GetDlgItem(dialog,IDC_MAIL_DESTINATION_SEARCH);
    const auto list = GetDlgItem(dialog,IDC_MAIL_DESTINATION_LIST);
    const bool showMailbox = !form.items.front().mailboxLabel.empty();
    const auto heading = std::wstring(L"폴더 선택 · ") + form.action;
    SetWindowTextW(dialog,heading.c_str());
    SetDlgItemTextW(dialog,IDOK,form.action);
    ui::style_dialog_field(edit,core);
    SendMessageW(edit,EM_SETCUEBANNER,TRUE,reinterpret_cast<LPARAM>(showMailbox ? L"사서함 또는 폴더 검색" : L"폴더 검색"));
    (void)ui::style_list(core,list);
    SendMessageW(list,CCM_SETUNICODEFORMAT,TRUE,0);
    ListView_SetExtendedListViewStyle(list,LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_LABELTIP);
    RECT area{};
    GetClientRect(list,&area);
    const auto width = area.right - (core.high_contrast() ? GetSystemMetricsForDpi(SM_CXVSCROLL,core.dpi()) : 0);
    LVCOLUMNW column{LVCF_WIDTH | LVCF_TEXT};
    column.cx = showMailbox ? width * 3 / 4 : width;
    column.pszText = const_cast<wchar_t*>(L"폴더 경로");
    ListView_InsertColumn(list,0,&column);
    if (showMailbox) {
        column.cx = width - column.cx;
        column.pszText = const_cast<wchar_t*>(L"사서함");
        ListView_InsertColumn(list,1,&column);
    }
    (void)ui::style_tool_button(GetDlgItem(dialog,IDOK),core,ui::ToolIcon::apply);
    (void)ui::style_tool_button(GetDlgItem(dialog,IDCANCEL),core,ui::ToolIcon::close);
    update_results(dialog,form);
    SetFocus(edit);
}

INT_PTR CALLBACK destination_proc(HWND dialog,UINT message,WPARAM wp,LPARAM lp) {
    if (message == WM_INITDIALOG) {
        initialize(dialog,*reinterpret_cast<Form*>(lp));
        return FALSE;
    }
    auto* form = reinterpret_cast<Form*>(GetWindowLongPtrW(dialog,DWLP_USER));
    if (!form) return FALSE;
    const auto list = GetDlgItem(dialog,IDC_MAIL_DESTINATION_LIST);
    if (message == WM_COMMAND) {
        if (LOWORD(wp) == IDC_MAIL_DESTINATION_SEARCH && HIWORD(wp) == EN_CHANGE) {
            update_results(dialog,*form);
            return TRUE;
        }
        if (LOWORD(wp) == IDCANCEL) {
            EndDialog(dialog,IDCANCEL);
            return TRUE;
        }
        if (LOWORD(wp) == IDOK) {
            const auto index = ListView_GetNextItem(list,-1,LVNI_SELECTED);
            if (index >= 0 && static_cast<size_t>(index) < form->visible.size()) {
                form->selected = form->visible[index];
                EndDialog(dialog,IDOK);
            }
            return TRUE;
        }
    }
    if (message != WM_NOTIFY) return FALSE;
    const auto& header = *reinterpret_cast<const NMHDR*>(lp);
    if (header.hwndFrom != list) return FALSE;
    if (header.code == LVN_GETDISPINFOW) {
        auto& item = reinterpret_cast<NMLVDISPINFOW*>(lp)->item;
        if ((item.mask & LVIF_TEXT) && item.iItem >= 0 && static_cast<size_t>(item.iItem) < form->visible.size()) {
            auto& destination = form->items[form->visible[item.iItem]];
            item.pszText = (item.iSubItem ? destination.mailboxLabel : destination.pathLabel).data();
        }
    } else if (header.code == LVN_ITEMCHANGED || header.code == LVN_ODSTATECHANGED) {
        ui::set_tool_button_enabled(GetDlgItem(dialog,IDOK),ListView_GetSelectedCount(list) != 0);
    } else if (header.code == NM_DBLCLK && reinterpret_cast<const NMITEMACTIVATE*>(lp)->iItem >= 0) {
        SendMessageW(dialog,WM_COMMAND,IDOK,0);
    }
    return FALSE;
}
}

std::optional<FolderDestination> pick_folder_destination(HWND owner,ui::Theme theme,
    std::vector<FolderDestination> destinations,const wchar_t* action) {
    if (destinations.empty()) return {};
    Form form{ui::DialogAppearance(theme),action,std::move(destinations)};
    form.searchText.reserve(form.items.size());
    form.visible.reserve(form.items.size());
    for (const auto& item : form.items) {
        auto& text = form.searchText.emplace_back(item.pathLabel + L' ' + item.mailboxLabel);
        CharLowerBuffW(text.data(),static_cast<DWORD>(text.size()));
    }
    const auto result = DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(IDD_MAIL_DESTINATION),owner,
        destination_proc,reinterpret_cast<LPARAM>(&form));
    if (result == -1) throw std::runtime_error("대상 폴더 선택 창을 열 수 없습니다.");
    if (result == IDOK && form.selected) return std::move(form.items[*form.selected]);
    return {};
}
}
