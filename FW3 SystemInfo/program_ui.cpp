#include "program_ui.hpp"

#include "Fw3DocumentUi.hpp"
#include <algorithm>

namespace sysinfo {
namespace {

namespace ui = fw3::ui;
constexpr int links_dialog = 105, links_list = 1101, links_summary = 1102, links_copy = 1103;

struct Dialog {
    ui::DialogAppearance appearance;
    ui::DetailImages images;
    const ProgramScan& scan;
    HWND list{}, summary{}, copy{}, close{};

    Dialog(ui::Theme theme, const ProgramScan& data) : appearance(theme), scan(data) {}
};

void arrange(HWND hwnd, Dialog& dialog) {
    RECT area{};
    GetClientRect(hwnd, &area);
    const auto& ui = dialog.appearance.core;
    const int pad = ui.px(ui::space::sm);
    const int button = ui.px(ui::metrics::toolbarButton);
    const int footer = area.bottom - pad - button;
    ui::place(dialog.summary, {pad, pad, area.right - pad, pad + 2 * button});
    ui::place(dialog.list, {pad, 2 * pad + 2 * button, area.right - pad, footer - pad});
    ui::place(dialog.copy, {pad, footer, pad + ui.px(100), footer + button});
    ui::place(dialog.close, {area.right - pad - ui.px(76), footer, area.right - pad, footer + button});
}

const wchar_t* association(View source) {
    if (source == L"install-location") return L"설치 폴더";
    if (source == L"msi-component") return L"MSI 구성 요소";
    if (source == L"msi-file-table") return L"MSI 파일 테이블";
    if (source == L"display-icon") return L"등록 아이콘";
    if (source == L"uninstaller") return L"제거 프로그램";
    if (source == L"app-paths") return L"App Paths";
    if (source == L"msi-registry-table") return L"MSI 레지스트리 테이블";
    if (source == L"startup-reference") return L"시작 프로그램";
    if (source == L"service-reference") return L"서비스 참조";
    if (source == L"file-association") return L"파일 연결";
    if (source == L"com-server") return L"COM 서버";
    if (source == L"registry-path-reference") return L"레지스트리 값의 실제 경로";
    if (source == L"registry-product-code") return L"제품 코드 일치";
    if (source == L"registry-linked-registration") return L"연결된 Windows 등록";
    if (source == L"registry-app-branch") return L"설치 경로가 확인된 레지스트리 하위 키";
    if (source == L"shortcut-target") return L"바로가기 대상 일치";
    if (source == L"data-folder-name") return L"데이터 폴더명 일치";
    if (source == L"registered-data-folder") return L"레지스트리에 연결된 데이터 폴더";
    if (source == L"install-trace-created") return L"설치 추적 · 생성";
    if (source == L"install-trace-modified") return L"설치 추적 · 변경";
    return L"제거 등록";
}

constexpr int force_dialog = 106, force_files = 1111, force_registry = 1112, force_summary = 1113;
constexpr int file_heading = 1114, registry_heading = 1115, force_all = 1116, force_selected = 1117;

struct ForceDialog {
    ui::DialogAppearance appearance;
    ui::DetailImages file_images, registry_images;
    const ProgramForcePlan& plan;
    HWND files{}, registry{};
    std::optional<ProgramForceSelection> result;

    ForceDialog(ui::Theme theme, const ProgramForcePlan& data) : appearance(theme), plan(data) {}
};

void arrange_force(HWND hwnd, ForceDialog& dialog) {
    RECT area{};
    GetClientRect(hwnd, &area);
    const auto& core = dialog.appearance.core;
    const int pad = core.px(ui::space::sm), row = core.px(ui::metrics::toolbarButton);
    const int right = area.right - pad, footer = area.bottom - pad - row;
    const int first = pad + 3 * row;
    const int middle = first + (footer - first) / 2;
    ui::place(GetDlgItem(hwnd, force_summary), {pad, pad, right, first});
    ui::place(GetDlgItem(hwnd, file_heading), {pad, first, right, first + row});
    ui::place(dialog.files, {pad, first + row, right, middle - pad});
    ui::place(GetDlgItem(hwnd, registry_heading), {pad, middle, right, middle + row});
    ui::place(dialog.registry, {pad, middle + row, right, footer - pad});
    ui::place(GetDlgItem(hwnd, force_all), {pad, footer, pad + core.px(100), footer + row});
    ui::place(GetDlgItem(hwnd, force_selected), {pad + core.px(104), footer, pad + core.px(204), footer + row});
    ui::place(GetDlgItem(hwnd, IDCANCEL), {right - core.px(76), footer, right, footer + row});
}

std::vector<size_t> selected_removal_rows(HWND list, const std::vector<bool>& can_remove) {
    std::vector<size_t> result;
    for (int row = -1; (row = ListView_GetNextItem(list, row, LVNI_SELECTED)) != -1;) {
        const auto index = static_cast<size_t>(row);
        if (index < can_remove.size() && can_remove[index]) result.push_back(index);
    }
    return result;
}

bool any_selected(HWND list, const std::vector<bool>& can_remove) {
    for (int row = -1; (row = ListView_GetNextItem(list, row, LVNI_SELECTED)) != -1;) {
        const auto index = static_cast<size_t>(row);
        if (index < can_remove.size() && can_remove[index]) return true;
    }
    return false;
}

void set_force_columns(HWND list, const ui::Context& core) {
    constexpr const wchar_t* titles[]{L"경로", L"삭제 대상", L"확인 근거", L"크기"};
    constexpr int widths[]{450, 88, 128, 100};
    for (int i = 0; i < 4; ++i) {
        LVCOLUMNW col{};
        col.mask = LVCF_TEXT | LVCF_WIDTH;
        col.pszText = const_cast<LPWSTR>(titles[i]);
        col.cx = core.px(widths[i]);
        ListView_InsertColumn(list, i, &col);
    }
}

INT_PTR CALLBACK force_proc(HWND hwnd, UINT message, WPARAM wp, LPARAM lp) {
    auto* dialog = reinterpret_cast<ForceDialog*>(GetWindowLongPtrW(hwnd, DWLP_USER));
    if (message == WM_INITDIALOG) {
        dialog = reinterpret_cast<ForceDialog*>(lp);
        SetWindowLongPtrW(hwnd, DWLP_USER, lp);
        dialog->files = GetDlgItem(hwnd, force_files);
        dialog->registry = GetDlgItem(hwnd, force_registry);
        const auto& plan = dialog->plan;
        SetWindowTextW(hwnd, (plan.program.name + (plan.leftovers ? L" — 일반 제거 후 남은 항목" : L" — 강제 제거")).c_str());
        if (plan.leftovers) SetDlgItemTextW(hwnd, IDCANCEL, L"남겨두기");
        Text summary = plan.leftovers ? L"제거 전 스캔에서 발견한 연결 중 현재 남아 있는 항목입니다. " : L"Ctrl 또는 Shift로 여러 항목을 선택할 수 있습니다. ";
        summary += L"전체 삭제는 ‘삭제 가능’ 항목에 적용됩니다.";
        if (plan.restriction == L"msi-managed")
            summary += L"\r\n이 프로그램은 Windows Installer가 관리하고 있습니다. 등록된 제거 도구로 제거할 수 있습니다.";
        else if (plan.restriction == L"no-exclusive-folder")
            summary += L"\r\n전용 설치 폴더를 확인할 수 없습니다.";
        else if (plan.restriction == L"still-registered")
            summary += L"\r\n설치 등록이 남아 있어 현재 항목은 조회용으로 표시합니다.";
        if (!plan.scan.warnings.empty())
            summary += L"\r\n스캔 참고 " + std::to_wstring(plan.scan.warnings.size()) + L"건 · " + plan.scan.warnings.front();
        SetDlgItemTextW(hwnd, force_summary, summary.c_str());
        dialog->appearance.apply(hwnd, GetDpiForWindow(hwnd));
        const auto& core = dialog->appearance.core;
        for (const auto list : {dialog->files, dialog->registry}) {
            ListView_SetExtendedListViewStyle(list, LVS_EX_DOUBLEBUFFER | LVS_EX_FULLROWSELECT | LVS_EX_LABELTIP);
            (void)ui::style_list(core, list);
            set_force_columns(list, core);
        }
        (void)dialog->file_images.reset(dialog->files, core.dpi());
        (void)dialog->registry_images.reset(dialog->registry, core.dpi());
        ListView_SetItemCountEx(dialog->files, static_cast<int>(plan.scan.files.size()), LVSICF_NOSCROLL);
        ListView_SetItemCountEx(dialog->registry, static_cast<int>(plan.scan.registry.size()), LVSICF_NOSCROLL);
        const auto all = all_program_targets(plan);
        const auto files_title = L"파일   삭제 가능 " + std::to_wstring(all.files.size()) + L" / " +
                                 std::to_wstring(plan.scan.files.size());
        const auto registry_title = L"레지스트리   삭제 가능 " + std::to_wstring(all.registry.size()) + L" / " +
                                    std::to_wstring(plan.scan.registry.size());
        SetDlgItemTextW(hwnd, file_heading, files_title.c_str());
        SetDlgItemTextW(hwnd, registry_heading, registry_title.c_str());
        core.set_font(GetDlgItem(hwnd, file_heading), ui::Type::strong);
        core.set_font(GetDlgItem(hwnd, registry_heading), ui::Type::strong);
        for (const int control : {force_all, force_selected, IDCANCEL})
            (void)ui::style_button(GetDlgItem(hwnd, control), ui::Button::secondary);
        EnableWindow(GetDlgItem(hwnd, force_all), !all.files.empty() || !all.registry.empty());
        EnableWindow(GetDlgItem(hwnd, force_selected), FALSE);
        arrange_force(hwnd, *dialog);
        return TRUE;
    }
    if (!dialog) return FALSE;
    if (message == WM_SIZE) {
        arrange_force(hwnd, *dialog);
        return TRUE;
    }
    if (message == WM_GETMINMAXINFO) {
        const auto& core = dialog->appearance.core;
        reinterpret_cast<MINMAXINFO*>(lp)->ptMinTrackSize = {core.px(510), core.px(420)};
        return TRUE;
    }
    if (message == WM_NOTIFY) {
        const auto* header = reinterpret_cast<const NMHDR*>(lp);
        const bool files = header->hwndFrom == dialog->files;
        if (!files && header->hwndFrom != dialog->registry) return FALSE;
        if (header->code == LVN_GETDISPINFOW) {
            auto& item = reinterpret_cast<NMLVDISPINFOW*>(lp)->item;
            const auto& available = files ? dialog->plan.can_remove_file : dialog->plan.can_remove_registry;
            if ((item.mask & LVIF_TEXT) && item.pszText && item.cchTextMax > 0 &&
                item.iItem >= 0 && static_cast<size_t>(item.iItem) < available.size()) {
                const auto i = static_cast<size_t>(item.iItem);
                const auto& scan = dialog->plan.scan;
                const wchar_t* source = files ? scan.files[i].source : scan.registry[i].source;
                const auto size = files && item.iSubItem == 3 ? display_bytes(scan.files[i].bytes) : Text{};
                const wchar_t* value = item.iSubItem == 0 ? (files ? scan.files[i].path.c_str() : scan.registry[i].path.c_str()) :
                    item.iSubItem == 1 ? (available[i] ? L"삭제 가능" : L"조회용") :
                    item.iSubItem == 2 ? association(source) : size.c_str();
                wcsncpy_s(item.pszText, static_cast<size_t>(item.cchTextMax), value, _TRUNCATE);
            }
            return TRUE;
        }
        if (header->code == LVN_ITEMCHANGED || header->code == LVN_ODSTATECHANGED)
            EnableWindow(GetDlgItem(hwnd, force_selected), any_selected(dialog->files, dialog->plan.can_remove_file) ||
                         any_selected(dialog->registry, dialog->plan.can_remove_registry));
        return FALSE;
    }
    if (message == WM_COMMAND) {
        const int command = LOWORD(wp);
        if (command == IDCANCEL) { EndDialog(hwnd, 0); return TRUE; }
        if (command == force_all || command == force_selected) {
            auto selection = command == force_all ? all_program_targets(dialog->plan) : ProgramForceSelection{
                selected_removal_rows(dialog->files, dialog->plan.can_remove_file),
                selected_removal_rows(dialog->registry, dialog->plan.can_remove_registry)};
            if (selection.files.empty() && selection.registry.empty()) return TRUE;
            auto prompt = L"파일 " + std::to_wstring(selection.files.size()) + L"개와 레지스트리 " +
                std::to_wstring(selection.registry.size()) + L"개를 영구 삭제하시겠습니까?\r\n백업을 만들지 않으며 SystemInfo에서 복원할 수 없습니다.";
            if (!dialog->plan.removable_data_folders.empty() && !selection.files.empty())
                prompt += L"\r\n프로그램 데이터에는 저장 데이터나 환경설정이 포함될 수 있습니다.";
            if (MessageBoxW(hwnd, prompt.c_str(), dialog->plan.leftovers ? L"남은 항목 삭제 확인" : L"강제 제거 확인",
                            MB_YESNO | MB_DEFBUTTON2 | MB_ICONWARNING) == IDYES) {
                dialog->result = std::move(selection);
                EndDialog(hwnd, IDOK);
            }
            return TRUE;
        }
    }
    return FALSE;
}

Text link_cell(const ProgramScan& scan, size_t row, int column) {
    if (row < scan.registry.size()) {
        const auto& key = scan.registry[row];
        switch (column) {
        case 0: return L"레지스트리";
        case 1: return key.path;
        case 3: return association(key.source);
        }
    } else if (const auto file = row - scan.registry.size(); file < scan.files.size()) {
        const auto& entry = scan.files[file];
        switch (column) {
        case 0: return L"파일";
        case 1: return entry.path;
        case 2: return display_bytes(entry.bytes);
        case 3: return association(entry.source);
        }
    }
    return {};
}

void copy_path(HWND owner, View path) {
    if (path.empty() || !OpenClipboard(owner)) return;
    const size_t bytes = (path.size() + 1) * sizeof(wchar_t);
    HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (memory) {
        if (auto* data = static_cast<wchar_t*>(GlobalLock(memory))) {
            std::copy(path.begin(), path.end(), data);
            data[path.size()] = L'\0';
            GlobalUnlock(memory);
            if (EmptyClipboard() && SetClipboardData(CF_UNICODETEXT, memory)) memory = nullptr;
        }
        if (memory) GlobalFree(memory);
    }
    CloseClipboard();
}

INT_PTR CALLBACK links_proc(HWND hwnd, UINT message, WPARAM wp, LPARAM lp) {
    auto* dialog = reinterpret_cast<Dialog*>(GetWindowLongPtrW(hwnd, DWLP_USER));
    if (message == WM_INITDIALOG) {
        dialog = reinterpret_cast<Dialog*>(lp);
        SetWindowLongPtrW(hwnd, DWLP_USER, lp);
        dialog->list = GetDlgItem(hwnd, links_list);
        dialog->summary = GetDlgItem(hwnd, links_summary);
        dialog->copy = GetDlgItem(hwnd, links_copy);
        dialog->close = GetDlgItem(hwnd, IDOK);
        const auto& scan = dialog->scan;
        SetWindowTextW(hwnd, (scan.name + L" — 연결 정보").c_str());
        Text summary = L"확인된 용량 " + display_bytes(scan.bytes) + L"   ·   파일 " + std::to_wstring(scan.file_count) +
            L"개   ·   레지스트리 " + std::to_wstring(scan.registry.size()) + L"개";
        if (!scan.warnings.empty()) {
            summary += L"\r\n스캔 참고 " + std::to_wstring(scan.warnings.size()) + L"건   ·   ";
            for (size_t i = 0; i < scan.warnings.size(); ++i) {
                if (i) summary += L" / ";
                summary += scan.warnings[i];
            }
        }
        SetWindowTextW(dialog->summary, summary.c_str());
        dialog->appearance.apply(hwnd, GetDpiForWindow(hwnd));
        auto& core = dialog->appearance.core;
        (void)ui::style_list(core, dialog->list);
        (void)dialog->images.reset(dialog->list, core.dpi());
        (void)ui::style_button(dialog->copy, ui::Button::secondary);
        (void)ui::style_button(dialog->close, ui::Button::primary);
        ListView_SetExtendedListViewStyle(dialog->list, LVS_EX_DOUBLEBUFFER | LVS_EX_FULLROWSELECT | LVS_EX_LABELTIP);
        const wchar_t* labels[]{L"유형", L"연결 경로", L"크기", L"확인 근거"};
        constexpr int widths[]{88, 530, 96, 130};
        for (int i = 0; i < 4; ++i) {
            LVCOLUMNW column{};
            column.mask = LVCF_TEXT | LVCF_WIDTH;
            column.pszText = const_cast<LPWSTR>(labels[i]);
            column.cx = core.px(widths[i]);
            ListView_InsertColumn(dialog->list, i, &column);
        }
        ListView_SetItemCountEx(dialog->list, static_cast<int>(scan.files.size() + scan.registry.size()), LVSICF_NOSCROLL);
        EnableWindow(dialog->copy, FALSE);
        arrange(hwnd, *dialog);
        return TRUE;
    }
    if (!dialog) return FALSE;
    switch (message) {
    case WM_SIZE:
        arrange(hwnd, *dialog);
        return TRUE;
    case WM_GETMINMAXINFO:
        reinterpret_cast<MINMAXINFO*>(lp)->ptMinTrackSize =
            {dialog->appearance.core.px(460), dialog->appearance.core.px(300)};
        return TRUE;
    case WM_NOTIFY: {
        const auto* header = reinterpret_cast<const NMHDR*>(lp);
        if (header->hwndFrom != dialog->list) break;
        if (header->code == LVN_GETDISPINFOW) {
            auto& item = reinterpret_cast<NMLVDISPINFOW*>(lp)->item;
            if ((item.mask & LVIF_TEXT) && item.pszText && item.cchTextMax > 0 && item.iItem >= 0) {
                const auto text = link_cell(dialog->scan, static_cast<size_t>(item.iItem), item.iSubItem);
                wcsncpy_s(item.pszText, static_cast<size_t>(item.cchTextMax), text.c_str(), _TRUNCATE);
            }
            return TRUE;
        }
        if (header->code == LVN_ITEMCHANGED || header->code == LVN_ODSTATECHANGED)
            EnableWindow(dialog->copy, ListView_GetNextItem(dialog->list, -1, LVNI_SELECTED) >= 0);
        break;
    }
    case WM_COMMAND:
        if (LOWORD(wp) == IDOK || LOWORD(wp) == IDCANCEL) {
            EndDialog(hwnd, 0);
            return TRUE;
        }
        if (LOWORD(wp) == links_copy) {
            const int selected = ListView_GetNextItem(dialog->list, -1, LVNI_SELECTED);
            if (selected >= 0) copy_path(hwnd, link_cell(dialog->scan, static_cast<size_t>(selected), 1));
            return TRUE;
        }
        break;
    }
    return FALSE;
}

} // namespace

HRESULT choose_installer(HWND owner, fs::path& path) {
    constexpr GUID client{0x117d148a, 0x9e6e, 0x485e, {0x87, 0x36, 0x21, 0xcc, 0xd5, 0xb3, 0x8f, 0xb7}};
    return ui::choose_open_file(owner, client, path, L"설치 파일 선택", L"설치 파일 (*.msi, *.exe)", L"*.msi;*.exe");
}

Text display_bytes(std::optional<ULONGLONG> bytes) {
    if (!bytes) return {};
    constexpr const wchar_t* units[]{L"B", L"KiB", L"MiB", L"GiB", L"TiB", L"PiB"};
    if (*bytes < 1024) return std::to_wstring(*bytes) + L" B";
    double value = static_cast<double>(*bytes);
    size_t unit = 0;
    while (value >= 1024 && unit + 1 < std::size(units)) {
        value /= 1024;
        ++unit;
    }
    wchar_t formatted[64]{};
    swprintf_s(formatted, L"%.1f %s", value, units[unit]);
    return formatted;
}

void show_program_links(HWND owner, ui::Theme theme, const ProgramScan& scan) {
    Dialog context(theme, scan);
    DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(links_dialog), owner, links_proc,
                    reinterpret_cast<LPARAM>(&context));
}

std::optional<ProgramForceSelection> show_program_removal(HWND owner, ui::Theme theme,
                                                         const ProgramForcePlan& plan) {
    ForceDialog context(theme, plan);
    DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(force_dialog), owner, force_proc,
                    reinterpret_cast<LPARAM>(&context));
    return std::move(context.result);
}

} // namespace sysinfo

