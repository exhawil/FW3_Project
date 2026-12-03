#include "open_files.hpp"
#include "resource.h"
#include "toolbar.hpp"
#include <commctrl.h>
#include <shlobj.h>
#include <windowsx.h>
#include <algorithm>
#include <future>
#include <thread>

namespace openfiles {
namespace {
namespace ui = fw3::ui;
constexpr UINT_PTR snapshotTimer = 1;
constexpr wchar_t settingsKey[] = L"FW3 Search";
constexpr const wchar_t* headers[] = {L"파일 경로", L"프로세스", L"PID", L"실행 파일 경로"};

std::wstring folderPrefix(const std::wstring& folder) {
    if (folder.empty()) return {};
    std::wstring full(32768, L'\0');
    const auto size = GetFullPathNameW(folder.c_str(), static_cast<DWORD>(full.size()), full.data(), nullptr);
    if (size && size < full.size()) full.resize(size);
    else full = folder;
    if (full.starts_with(L"\\\\?\\UNC\\")) full = L"\\\\" + full.substr(8);
    else if (full.size() > 6 && full.starts_with(L"\\\\?\\") && full[5] == L':') full.erase(0, 4);
    if (!full.ends_with(L'\\')) full += L'\\';
    return full;
}

bool contains(const std::wstring& text, const std::wstring& query) {
    return text.size() >= query.size() && FindStringOrdinal(FIND_FROMSTART, text.data(),
        static_cast<int>(text.size()), query.data(), static_cast<int>(query.size()), TRUE) >= 0;
}

int compare(const std::wstring& a, const std::wstring& b) {
    return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) - CSTR_EQUAL;
}

class Dialog {
    HWND window = nullptr, list = nullptr, status = nullptr;
    std::wstring folder;
    Snapshot snapshot;
    std::vector<size_t> rows;
    int column = 0;
    int widths[ARRAYSIZE(headers)]{340, 125, 62, 255};
    bool descending = false;
    std::future<Snapshot> pending;
    std::jthread worker;
    ui::DialogAppearance appearance;
    ui::DetailImages detail;

    int scale(int size) const { return appearance.core.px(size); }
    HWND control(int id) const { return GetDlgItem(window, id); }

    void layout() const {
        RECT client{};
        GetClientRect(window, &client);
        const int margin = scale(14), gap = scale(8), height = scale(ui::space::control);
        int right = client.right - margin;
        for (const auto id : {IDCANCEL, ID_OPEN_FILE_REFRESH, ID_OPEN_FILE_SCOPE}) {
            const int width = scale(id == ID_OPEN_FILE_SCOPE ? 113 : 75);
            MoveWindow(control(id), right - width, margin, width, height, TRUE);
            right -= width + gap;
        }
        MoveWindow(control(ID_OPEN_FILE_SEARCH), margin, margin + scale(2), std::max(0, right - margin),
            height - scale(4), TRUE);
        const int top = margin + height + scale(10);
        MoveWindow(list, margin, top, client.right - 2 * margin,
            std::max(0L, client.bottom - top - scale(39)), TRUE);
        MoveWindow(status, margin, std::max(0L, client.bottom - scale(28)), client.right - 2 * margin,
            scale(20), TRUE);
    }

    void setArrows() {
        const auto header = ListView_GetHeader(list);
        for (int i = 0; i < ARRAYSIZE(headers); ++i) {
            HDITEMW label{};
            label.mask = HDI_FORMAT;
            Header_GetItem(header, i, &label);
            label.fmt &= ~(HDF_SORTUP | HDF_SORTDOWN);
            if (i == column) label.fmt |= descending ? HDF_SORTDOWN : HDF_SORTUP;
            Header_SetItem(header, i, &label);
        }
    }

    void updateRows() {
        const bool scoped = !folder.empty() && IsDlgButtonChecked(window, ID_OPEN_FILE_SCOPE) == BST_CHECKED;
        const auto search = control(ID_OPEN_FILE_SEARCH);
        std::wstring query(static_cast<size_t>(GetWindowTextLengthW(search)) + 1, L'\0');
        query.resize(GetWindowTextW(search, query.data(), static_cast<int>(query.size())));
        rows.clear();
        for (size_t i = 0; i < snapshot.entries.size(); ++i) {
            const auto& entry = snapshot.entries[i];
            if (scoped && (entry.path.size() < folder.size() || CompareStringOrdinal(entry.path.data(),
                static_cast<int>(folder.size()), folder.data(), static_cast<int>(folder.size()), TRUE) != CSTR_EQUAL))
                continue;
            if (!query.empty() && !contains(entry.path, query) && !contains(entry.process, query) &&
                !contains(entry.executable, query) && !contains(std::to_wstring(entry.pid), query)) continue;
            rows.push_back(i);
        }
        std::sort(rows.begin(), rows.end(), [&](size_t i, size_t j) {
            const auto& a = snapshot.entries[i];
            const auto& b = snapshot.entries[j];
            int order = 0;
            switch (column) {
            case 0: order = compare(a.path, b.path); break;
            case 1: order = compare(a.process, b.process); break;
            case 2: order = (a.pid > b.pid) - (a.pid < b.pid); break;
            case 3: order = compare(a.executable, b.executable); break;
            }
            return order ? (descending ? order > 0 : order < 0) : i < j;
        });
        ListView_SetItemState(list, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
        ListView_SetItemCountEx(list, static_cast<int>(rows.size()), 0);
        InvalidateRect(list, nullptr, FALSE);
        setArrows();
        if (pending.valid()) return;
        auto caption = snapshot.error;
        if (caption.empty()) {
            caption = std::to_wstring(rows.size()) + L"개 파일·프로세스 조합";
            if (snapshot.inaccessible) caption += L"  ·  접근 제한 프로세스 " + std::to_wstring(snapshot.inaccessible) + L"개";
            if (snapshot.partial) caption += L"  ·  일부 결과만 표시";
        }
        SetWindowTextW(status, caption.c_str());
    }

    void refresh() {
        if (pending.valid()) return;
        std::packaged_task<Snapshot(std::stop_token)> task(capture);
        pending = task.get_future();
        SetWindowTextW(status, L"열린 파일을 조회하는 중…");
        EnableWindow(control(ID_OPEN_FILE_REFRESH), FALSE);
        if (!SetTimer(window, snapshotTimer, 40, nullptr)) {
            pending = {};
            EnableWindow(control(ID_OPEN_FILE_REFRESH), TRUE);
            SetWindowTextW(status, L"열린 파일 조회를 시작할 수 없습니다.");
            return;
        }
        try { worker = std::jthread(std::move(task)); }
        catch (...) {
            KillTimer(window, snapshotTimer);
            pending = {};
            EnableWindow(control(ID_OPEN_FILE_REFRESH), TRUE);
            SetWindowTextW(status, L"열린 파일 조회를 시작할 수 없습니다.");
        }
    }

    void receive() {
        if (!pending.valid() || pending.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
        KillTimer(window, snapshotTimer);
        try { snapshot = pending.get(); }
        catch (...) { snapshot = {{}, 0, false, L"열린 파일 조회 중 오류가 발생했습니다."}; }
        EnableWindow(control(ID_OPEN_FILE_REFRESH), TRUE);
        updateRows();
    }

    void display(LVITEMW& item) const {
        if (!(item.mask & LVIF_TEXT) || !item.pszText || item.cchTextMax <= 0 || item.iItem < 0 ||
            static_cast<size_t>(item.iItem) >= rows.size()) return;
        const auto& entry = snapshot.entries[rows[item.iItem]];
        std::wstring pid;
        const wchar_t* text = L"";
        switch (item.iSubItem) {
        case 0: text = entry.path.c_str(); break;
        case 1: text = entry.process.empty() ? L"확인할 수 없음" : entry.process.c_str(); break;
        case 2: pid = std::to_wstring(entry.pid); text = pid.c_str(); break;
        case 3: text = entry.executable.c_str(); break;
        }
        lstrcpynW(item.pszText, text, item.cchTextMax);
    }

    void reveal(int row) const {
        if (row < 0 || static_cast<size_t>(row) >= rows.size()) return;
        PIDLIST_ABSOLUTE id = nullptr;
        const auto& path = snapshot.entries[rows[row]].path;
        if (SUCCEEDED(SHParseDisplayName(path.c_str(), nullptr, &id, 0, nullptr))) {
            const auto result = SHOpenFolderAndSelectItems(id, 0, nullptr, 0);
            CoTaskMemFree(id);
            if (SUCCEEDED(result)) return;
        }
        MessageBoxW(window, L"이 파일을 탐색기에서 표시할 수 없습니다.", L"파일 위치", MB_OK | MB_ICONINFORMATION);
    }

    INT_PTR dispatch(UINT message, WPARAM wp, LPARAM lp) {
        switch (message) {
        case WM_INITDIALOG: {
            list = control(ID_OPEN_FILE_LIST);
            status = control(ID_OPEN_FILE_STATUS);
            appearance.apply(window, GetDpiForWindow(window));
            ListView_SetExtendedListViewStyle(list, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_LABELTIP);
            (void)ui::style_list(appearance.core, list);
            (void)detail.reset(list, appearance.core.dpi());
            toolbar::attach(control(ID_OPEN_FILE_SCOPE), toolbar::Glyph::Switch, appearance.core);
            toolbar::attach(control(ID_OPEN_FILE_REFRESH), toolbar::Glyph::Plain, appearance.core);
            toolbar::attach(control(IDCANCEL), toolbar::Glyph::Plain, appearance.core);
            int saved[ARRAYSIZE(headers)]{};
            if (ui::read_setting_data(settingsKey, L"OpenFilesColumnWidths", saved, sizeof(saved)))
                for (size_t i = 0; i < std::size(saved); ++i)
                    if (saved[i] >= 24 && saved[i] <= 10000) widths[i] = saved[i];
            for (int i = 0; i < ARRAYSIZE(headers); ++i) {
                LVCOLUMNW label{};
                label.mask = LVCF_FMT | LVCF_TEXT | LVCF_WIDTH;
                label.fmt = i == 2 ? LVCFMT_RIGHT : LVCFMT_LEFT;
                label.pszText = const_cast<wchar_t*>(headers[i]);
                label.cx = scale(widths[i]);
                ListView_InsertColumn(list, i, &label);
            }
            Edit_SetCueBannerTextFocused(control(ID_OPEN_FILE_SEARCH), L"파일 경로, 프로세스, PID 검색", TRUE);
            Edit_LimitText(control(ID_OPEN_FILE_SEARCH), 32767);
            EnableWindow(control(ID_OPEN_FILE_SCOPE), !folder.empty());
            layout();
            refresh();
            return TRUE;
        }
        case WM_GETMINMAXINFO:
            reinterpret_cast<MINMAXINFO*>(lp)->ptMinTrackSize = {scale(610), scale(260)};
            return TRUE;
        case WM_SIZE:
            if (list) layout();
            return TRUE;
        case WM_DPICHANGED: {
            appearance.apply(window, HIWORD(wp));
            (void)ui::style_list(appearance.core, list);
            (void)detail.reset(list, appearance.core.dpi());
            for (int i = 0; i < ARRAYSIZE(headers); ++i)
                ListView_SetColumnWidth(list, i, scale(widths[i]));
            return FALSE;
        }
        case WM_SETTINGCHANGE: case WM_SYSCOLORCHANGE:
            appearance.apply(window, GetDpiForWindow(window));
            (void)ui::style_list(appearance.core, list);
            return FALSE;
        case WM_TIMER:
            if (wp == snapshotTimer) receive();
            return TRUE;
        case WM_COMMAND:
            switch (LOWORD(wp)) {
            case IDCANCEL: KillTimer(window, snapshotTimer); worker.request_stop(); EndDialog(window, IDCANCEL); return TRUE;
            case ID_OPEN_FILE_REFRESH: refresh(); return TRUE;
            case ID_OPEN_FILE_SCOPE: updateRows(); return TRUE;
            case ID_OPEN_FILE_SEARCH:
                if (HIWORD(wp) == EN_CHANGE && list) updateRows();
                return TRUE;
            }
            break;
        case WM_NOTIFY: {
            const auto& notice = *reinterpret_cast<const NMHDR*>(lp);
            if (ui::report_column_resize(appearance.core, list, notice, widths, std::size(widths))) {
                ui::write_setting_data(settingsKey, L"OpenFilesColumnWidths", widths, sizeof(widths));
                return TRUE;
            }
            if (notice.hwndFrom != list) break;
            switch (reinterpret_cast<NMHDR*>(lp)->code) {
            case LVN_GETDISPINFOW:
                display(reinterpret_cast<NMLVDISPINFOW*>(lp)->item);
                return TRUE;
            case LVN_COLUMNCLICK: {
                const int selected = reinterpret_cast<NMLISTVIEW*>(lp)->iSubItem;
                if (selected == column) descending = !descending;
                else { column = selected; descending = false; }
                updateRows();
                return TRUE;
            }
            case NM_DBLCLK: reveal(reinterpret_cast<NMITEMACTIVATE*>(lp)->iItem); return TRUE;
            }
            break;
        }
        }
        return FALSE;
    }
public:
    Dialog(const std::wstring& scope, ui::Theme theme) : folder(folderPrefix(scope)), appearance(theme) {}
    static INT_PTR CALLBACK procedure(HWND window, UINT message, WPARAM wp, LPARAM lp) {
        if (message == WM_INITDIALOG) {
            reinterpret_cast<Dialog*>(lp)->window = window;
            SetWindowLongPtrW(window, DWLP_USER, lp);
        }
        auto* dialog = reinterpret_cast<Dialog*>(GetWindowLongPtrW(window, DWLP_USER));
        return dialog ? dialog->dispatch(message, wp, lp) : FALSE;
    }
};
}

void show(HWND owner, const std::wstring& folder, ui::Theme theme) {
    Dialog dialog(folder, theme);
    DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_OPEN_FILES), owner, Dialog::procedure,
        reinterpret_cast<LPARAM>(&dialog));
}
}
