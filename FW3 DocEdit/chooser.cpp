#include "chooser.hpp"
#include "docedit.hpp"
#include <algorithm>
#include <array>
#include <vector>

namespace docedit {
namespace {
namespace ui = fw3::ui;

struct Picker {
    ui::DialogAppearance appearance;
    const wchar_t* title;
    std::span<const Choice> items;
    std::vector<int> visible;
    int initial{}, result{-1};
    HWND filter{}, list{}, count{}, accept{}, cancel{};

    void select(int row) {
        if (visible.empty()) return;
        row = std::clamp(row, 0, static_cast<int>(visible.size()) - 1);
        ListView_SetItemState(list, row, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        ListView_EnsureVisible(list, row, FALSE);
    }
    int selected() const { return ListView_GetNextItem(list, -1, LVNI_SELECTED); }

    void update() {
        wchar_t text[257]{};
        GetWindowTextW(filter, text, static_cast<int>(std::size(text)));
        const std::wstring_view query(text);
        visible.clear();
        for (int i = 0; i < static_cast<int>(items.size()); ++i) {
            const auto& item = items[i];
            bool match = true;
            for (auto pos = query.find_first_not_of(L' '); pos != query.npos;) {
                auto end = query.find(L' ', pos);
                auto token = query.substr(pos, end - pos);
                const auto contains = [token](const std::wstring& value) {
                    return !value.empty() && FindStringOrdinal(FIND_FROMSTART, value.data(),
                        static_cast<int>(value.size()), token.data(), static_cast<int>(token.size()), TRUE) >= 0;
                };
                if (!contains(item.name) && !contains(item.detail)) { match = false; break; }
                pos = query.find_first_not_of(L' ', end);
            }
            if (match) visible.push_back(i);
        }
        ListView_SetItemState(list, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
        ListView_SetItemCountEx(list, static_cast<int>(visible.size()), 0);
        select(query.empty() ? initial : 0);
        InvalidateRect(list, nullptr, FALSE);
        const auto value = visible.empty() ? std::wstring(L"검색 결과 없음") :
            std::to_wstring(visible.size()) + L" / " + std::to_wstring(items.size());
        SetWindowTextW(count, value.c_str());
        EnableWindow(accept, !visible.empty());
    }

    static LRESULT CALLBACK key(HWND h, UINT msg, WPARAM key, LPARAM lp, UINT_PTR id, DWORD_PTR data) {
        auto& p = *reinterpret_cast<Picker*>(data);
        if (msg == WM_KEYDOWN && (key == VK_UP || key == VK_DOWN || key == VK_NEXT || key == VK_PRIOR)) {
            int step = key == VK_UP || key == VK_DOWN ? 1 : ListView_GetCountPerPage(p.list);
            p.select(p.selected() + (key == VK_UP || key == VK_PRIOR ? -step : step));
            return 0;
        }
        if (msg == WM_NCDESTROY) RemoveWindowSubclass(h, Picker::key, id);
        return DefSubclassProc(h, msg, key, lp);
    }

    void place(HWND dlg, UINT dpi) {
        appearance.apply(dlg, dpi);
        auto& core = appearance.core;
        RECT client{};
        GetClientRect(dlg, &client);
        const int width = core.dip(client.right), height = core.dip(client.bottom);
        ui::place(filter, core.rect(12, 12, width - 12, 40));
        ui::place(list, core.rect(12, 48, width - 12, height - 48));
        ui::place(count, core.rect(12, height - 40, width - 200, height - 12));
        ui::layout_dialog_actions(core, core.rect(12, height - 40, width - 12, height - 12), {}, std::array{accept,cancel});
        (void)ui::style_tool_button(accept, core, ui::ToolIcon::apply);
        (void)ui::style_tool_button(cancel, core, ui::ToolIcon::close);
        (void)ui::style_list(core, list);
        const auto available = ui::report_width(core, list);
        ListView_SetColumnWidth(list, 0, available * 57 / 100);
        ListView_SetColumnWidth(list, 1, available - available * 57 / 100);
    }

    bool create(HWND dlg) {
        SetWindowTextW(dlg, title);
        SetDialogDpiChangeBehavior(dlg, DDC_DISABLE_ALL, DDC_DISABLE_ALL);
        const auto control = [dlg](const wchar_t* type, const wchar_t* caption, DWORD style, int id) {
            return CreateWindowExW(0, type, caption, WS_CHILD | WS_VISIBLE | style, 0,0,0,0, dlg,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
        };
        control(WC_STATICW,L"검색",0,10);
        filter = control(WC_EDITW,L"",WS_TABSTOP | ES_AUTOHSCROLL | WS_BORDER,11);
        list = control(WC_LISTVIEWW,title,WS_TABSTOP | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS |
                       LVS_OWNERDATA | LVS_NOCOLUMNHEADER,12);
        count = control(WC_STATICW,L"",SS_CENTERIMAGE,13);
        accept = control(WC_BUTTONW,L"선택",WS_TABSTOP | BS_DEFPUSHBUTTON,IDOK);
        cancel = control(WC_BUTTONW,L"취소",WS_TABSTOP,IDCANCEL);
        if (!filter || !list || !count || !accept || !cancel) return false;
        SendMessageW(filter, EM_SETLIMITTEXT, 256, 0);
        SendMessageW(filter, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"이름 또는 상세 정보 검색"));
        SetWindowSubclass(filter, key, 1, reinterpret_cast<DWORD_PTR>(this));
        ListView_SetExtendedListViewStyle(list, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_LABELTIP);
        LVCOLUMNW col{LVCF_TEXT | LVCF_WIDTH};
        col.cx = 120;
        col.pszText = const_cast<wchar_t*>(L"이름");
        ListView_InsertColumn(list, 0, &col);
        col.pszText = const_cast<wchar_t*>(L"상세 정보");
        ListView_InsertColumn(list, 1, &col);
        const auto dpi = GetDpiForWindow(dlg);
        MONITORINFO screen{sizeof(screen)};
        GetMonitorInfoW(MonitorFromWindow(GetParent(dlg), MONITOR_DEFAULTTONEAREST), &screen);
        const auto area = screen.rcWork;
        const auto wanted = ui::window_size(dlg, dpi, 540, 388);
        const auto width = std::min(wanted.cx, area.right - area.left);
        const auto height = std::min(wanted.cy, area.bottom - area.top);
        RECT owner{};
        GetWindowRect(GetParent(dlg), &owner);
        SetWindowPos(dlg, nullptr, std::clamp((owner.left + owner.right - width)/2, area.left, area.right-width),
            std::clamp((owner.top + owner.bottom - height)/2, area.top, area.bottom-height),
            width, height, SWP_NOACTIVATE | SWP_NOZORDER);
        place(dlg, dpi);
        update();
        SetFocus(filter);
        return true;
    }

    static INT_PTR CALLBACK proc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp) try {
        auto* p = reinterpret_cast<Picker*>(GetWindowLongPtrW(dlg, DWLP_USER));
        if (msg == WM_INITDIALOG) {
            p = reinterpret_cast<Picker*>(lp);
            SetWindowLongPtrW(dlg, DWLP_USER, lp);
            if (!p->create(dlg)) EndDialog(dlg, -1);
            return FALSE;
        }
        if (!p) return FALSE;
        if (msg == WM_DPICHANGED) {
            ui::apply_dpi_rect(dlg, *reinterpret_cast<RECT*>(lp));
            p->place(dlg, HIWORD(wp));
            return TRUE;
        }
        if (msg == WM_COMMAND && LOWORD(wp) == 11 && HIWORD(wp) == EN_CHANGE && p->list) {
            p->update();
            return TRUE;
        }
        if (msg == WM_NOTIFY && reinterpret_cast<NMHDR*>(lp)->hwndFrom == p->list) {
            auto& header = *reinterpret_cast<NMHDR*>(lp);
            if (header.code == LVN_GETDISPINFOW) {
                auto& row = reinterpret_cast<NMLVDISPINFOW*>(lp)->item;
                if ((row.mask & LVIF_TEXT) && static_cast<size_t>(row.iItem) < p->visible.size()) {
                    const auto& item = p->items[p->visible[row.iItem]];
                    row.pszText = const_cast<wchar_t*>((row.iSubItem ? item.detail : item.name).c_str());
                }
                return TRUE;
            }
            if (header.code == NM_RETURN || (header.code == NM_DBLCLK &&
                reinterpret_cast<NMITEMACTIVATE*>(lp)->iItem >= 0)) {
                SendMessageW(dlg, WM_COMMAND, IDOK, 0);
                return TRUE;
            }
        }
        if (msg == WM_COMMAND && LOWORD(wp) == IDOK) {
            const int pos = p->selected();
            if (static_cast<size_t>(pos) < p->visible.size()) {
                p->result = p->items[p->visible[pos]].id;
                EndDialog(dlg, IDOK);
            }
            return TRUE;
        }
        if (msg == WM_CLOSE || (msg == WM_COMMAND && LOWORD(wp) == IDCANCEL)) {
            EndDialog(dlg, IDCANCEL);
            return TRUE;
        }
        return FALSE;
    } catch (...) {
        EndDialog(dlg, -1);
        return TRUE;
    }
};
}

int choose_action(HWND owner, fw3::ui::Theme theme, const wchar_t* title,
                  std::span<const Choice> choices, int initial) {
    struct Template { DLGTEMPLATE style; WORD menu{}, type{}, title{}; };
    alignas(DWORD) Template data{{WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME, 0,0,0,0,1,1}};
    Picker picker{ui::DialogAppearance(theme), title, choices, {}, initial};
    if (DialogBoxIndirectParamW(GetModuleHandleW(nullptr), &data.style, owner, Picker::proc,
                               reinterpret_cast<LPARAM>(&picker)) == -1)
        throw Error(L"검색 목록을 만들 수 없습니다.");
    return picker.result;
}
}
