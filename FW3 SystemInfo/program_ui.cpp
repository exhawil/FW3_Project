#include "program_ui.hpp"
#include "residues.hpp"
#include "start_menu.hpp"
#include "storage_cleanup.hpp"
#include "shell_extensions.hpp"
#include "task_cleanup.hpp"
#include "file_audit.hpp"
#include "startup_baseline.hpp"

#include "Fw3DocumentUi.hpp"
#include <shlobj.h>
#include <algorithm>
#include <functional>
#include <thread>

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

constexpr int details_dialog = 114, details_text = 1130, details_copy = 1131;
constexpr UINT details_ready = WM_APP + 1;

struct DetailsDialog {
    ui::DialogAppearance appearance;
    Text title, text, response;
    std::function<Text(std::stop_token)> query;
    std::jthread worker;
    bool closing = false;
};

View signature_label(SignatureStatus status) {
    switch (status) {
    case SignatureStatus::trusted: return L"로컬 신뢰 정책 통과";
    case SignatureStatus::unsigned_file: return L"서명 없음";
    case SignatureStatus::invalid: return L"서명 또는 파일 내용 불일치";
    case SignatureStatus::untrusted: return L"로컬 신뢰 정책 통과 못함";
    case SignatureStatus::unavailable: return L"확인할 수 없음";
    }
    return {};
}

Text file_audit_text(const FileAudit& audit) {
    Text text = L"파일   " + audit.path + L"\r\n크기   " + display_bytes(audit.bytes) +
        L"\r\n수정 일시   " + format_timestamp(audit.last_write, true) + L"\r\n\r\n디지털 서명   " + Text(signature_label(audit.status));
    if (!audit.signature_type.empty())
        text += audit.signature_type == L"catalog" ? L" (Windows 카탈로그)" : L" (파일에 포함)";
    if (!audit.signer.empty()) text += L"\r\n서명자   " + audit.signer;
    if (!audit.file_version.empty()) text += L"\r\n파일 버전   " + audit.file_version;
    if (!audit.product.empty()) text += L"\r\n제품 이름   " + audit.product;
    if (!audit.registered_company.empty()) text += L"\r\n파일에 기록된 회사   " + audit.registered_company;
    if (audit.verification_code) {
        wchar_t code[11]{};
        swprintf_s(code, L"0x%08X", static_cast<unsigned>(audit.verification_code));
        text += L"\r\nWindows 검증 코드   " + Text(code);
    }
    text += L"\r\nSHA-256   " + audit.sha256 + L"\r\n\r\n로컬 인증서 저장소를 사용했습니다. 인증서 해지 상태는 조회하지 않았습니다.";
    return text;
}

void arrange_details(HWND hwnd, const DetailsDialog& dialog) {
    RECT area{};
    GetClientRect(hwnd, &area);
    const auto& core = dialog.appearance.core;
    const int pad = core.px(ui::space::sm), row = core.px(ui::metrics::toolbarButton);
    const int right = area.right - pad, footer = area.bottom - pad - row;
    ui::place(GetDlgItem(hwnd, details_text), {pad, pad, right, footer - pad});
    ui::place(GetDlgItem(hwnd, details_copy), {pad, footer, pad + core.px(100), footer + row});
    ui::place(GetDlgItem(hwnd, IDCANCEL), {right - core.px(76), footer, right, footer + row});
}

INT_PTR CALLBACK details_proc(HWND hwnd, UINT message, WPARAM wp, LPARAM lp) {
    auto* dialog = reinterpret_cast<DetailsDialog*>(GetWindowLongPtrW(hwnd, DWLP_USER));
    if (message == WM_INITDIALOG) {
        dialog = reinterpret_cast<DetailsDialog*>(lp);
        SetWindowLongPtrW(hwnd, DWLP_USER, lp);
        dialog->appearance.apply(hwnd, GetDpiForWindow(hwnd));
        (void)ui::style_button(GetDlgItem(hwnd, details_copy), ui::Button::secondary);
        (void)ui::style_button(GetDlgItem(hwnd, IDCANCEL), ui::Button::primary);
        SetWindowTextW(hwnd, dialog->title.c_str());
        SetDlgItemTextW(hwnd, details_text, dialog->text.c_str());
        EnableWindow(GetDlgItem(hwnd, details_copy), !dialog->query);
        arrange_details(hwnd, *dialog);
        if (dialog->query) {
            dialog->worker = std::jthread([hwnd, dialog](std::stop_token cancellation) {
                try { dialog->response = dialog->query(cancellation); }
                catch (const Failure& error) { dialog->response = error.message; }
                catch (const std::exception&) { dialog->response = L"파일 정보를 확인할 수 없습니다."; }
                while (!PostMessageW(hwnd, details_ready, 0, 0)) {
                    if (GetLastError() != ERROR_NOT_ENOUGH_QUOTA || !IsWindow(hwnd)) break;
                    Sleep(1);
                }
            });
        }
        return TRUE;
    }
    if (!dialog) return FALSE;
    switch (message) {
    case details_ready:
        dialog->worker.join();
        if (dialog->closing) EndDialog(hwnd, 0);
        else {
            dialog->text = std::move(dialog->response);
            SetDlgItemTextW(hwnd, details_text, dialog->text.c_str());
            EnableWindow(GetDlgItem(hwnd, details_copy), TRUE);
        }
        return TRUE;
    case WM_SIZE:
        arrange_details(hwnd, *dialog);
        return TRUE;
    case WM_DPICHANGED:
        dialog->appearance.apply(hwnd, HIWORD(wp));
        ui::apply_dpi_rect(hwnd, *reinterpret_cast<const RECT*>(lp));
        arrange_details(hwnd, *dialog);
        return TRUE;
    case WM_GETMINMAXINFO:
        reinterpret_cast<MINMAXINFO*>(lp)->ptMinTrackSize =
            {dialog->appearance.core.px(380), dialog->appearance.core.px(230)};
        return TRUE;
    case WM_CLOSE:
        SendMessageW(hwnd, WM_COMMAND, IDCANCEL, 0);
        return TRUE;
    case WM_COMMAND:
        if (LOWORD(wp) == details_copy) {
            copy_path(hwnd, dialog->text);
            return TRUE;
        }
        if (LOWORD(wp) == IDCANCEL) {
            if (dialog->worker.joinable()) {
                dialog->closing = true;
                dialog->worker.request_stop();
                SetDlgItemTextW(hwnd, details_text, L"검사를 끝내는 중…");
            } else EndDialog(hwnd, 0);
            return TRUE;
        }
    }
    return FALSE;
}

void show_text_details(HWND hwnd, ui::Theme theme, Text title, Text text,
                       std::function<Text(std::stop_token)> query = {}) {
    DetailsDialog dialog{ui::DialogAppearance(theme), std::move(title), std::move(text), {}, std::move(query)};
    DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(details_dialog), hwnd, details_proc,
                    reinterpret_cast<LPARAM>(&dialog));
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

constexpr int cleanup_dialog = 107, cleanup_summary = 1121, cleanup_list = 1122, cleanup_apply = 1123, cleanup_history = 1124;
constexpr int cleanup_refresh = 1125, cleanup_details = 1126, cleanup_unresolved = 1127;
constexpr UINT cleanup_ready = WM_APP + 1;
constexpr UINT cleanup_selection_changed = WM_APP + 2;

struct CleanupColumn {
    const wchar_t* label;
    int width;
};

constexpr CleanupColumn association_columns[]{{L"확장자", 100}, {L"발견 근거", 290}, {L"누락된 실행 파일", 290},
    {L"ProgID / 앱 등록", 190}, {L"범위", 105}, {L"원래 열기 명령", 350}, {L"레지스트리 경로", 420}};
constexpr CleanupColumn association_history_columns[]{{L"상태", 105}, {L"정리 날짜", 145}, {L"확장자", 100},
    {L"원래 열기 명령", 350}, {L"레지스트리 경로", 420}, {L"백업 ID", 315}};
constexpr CleanupColumn app_paths_columns[]{{L"등록 이름", 145}, {L"발견 근거", 190}, {L"누락된 실행 파일", 290},
    {L"범위", 105}, {L"원래 기본값", 340}, {L"레지스트리 경로", 420}};
constexpr CleanupColumn app_paths_history_columns[]{{L"상태", 105}, {L"정리 날짜", 145}, {L"등록 이름", 145},
    {L"원래 기본값", 350}, {L"레지스트리 경로", 420}, {L"백업 ID", 315}};
constexpr CleanupColumn shell_columns[]{{L"판정", 134}, {L"등록 이름", 170}, {L"파일 유형 / 위치", 145},
    {L"DLL 경로", 290}, {L"CLSID", 315}, {L"등록 경로", 430}, {L"COM 서버 키", 430}, {L"서버 원래 값", 360}};
constexpr CleanupColumn task_cleanup_columns[]{{L"작업 이름", 175}, {L"발견 근거", 190}, {L"대상 경로", 245},
    {L"실행 조건", 130}, {L"원래 명령", 385}, {L"작업 등록 경로", 315}};
constexpr CleanupColumn task_cleanup_history_columns[]{{L"상태", 115}, {L"비활성화 날짜", 145},
    {L"작업 등록 경로", 420}, {L"백업 ID", 315}};
constexpr CleanupColumn start_menu_columns[]{{L"바로가기", 160}, {L"범위", 100}, {L"누락된 대상", 310}, {L"바로가기 경로", 400}};
constexpr CleanupColumn storage_columns[]{{L"분류", 132}, {L"항목", 215}, {L"크기", 90}, {L"날짜", 145}, {L"위치", 430}};
constexpr const wchar_t* storage_categories[]{L"임시 파일", L"오류 보고서 및 덤프", L"휴지통"};
enum class CleanupPage { associations, app_paths, registry_history, shell_extensions, tasks, task_history, start_menu, storage };

struct CleanupLabels {
    const wchar_t* title;
    std::span<const CleanupColumn> columns;
    const wchar_t* scanning;
    const wchar_t* applying;
    const wchar_t* empty;
    const wchar_t* confirm;
    const wchar_t* backup;
};

constexpr CleanupLabels association_labels{L"파일 연결 정리", association_columns,
    L"실행 파일이 사라진 파일 연결을 찾는 중…", L"선택한 파일 연결을 백업하고 정리하는 중…",
    L"정리할 파일 연결을 찾지 못했습니다.", L"파일을 다시 열 때 기본 앱을 선택해야 할 수 있습니다.", L"백업 파일"};
constexpr CleanupLabels association_history_labels{L"파일 연결 정리 기록", association_history_columns,
    L"파일 연결 정리 기록을 읽는 중…", L"선택한 열기 명령을 복원하는 중…",
    L"기록된 파일 연결 정리가 없습니다.", L"", L""};
constexpr CleanupLabels app_paths_labels{L"App Paths 정리", app_paths_columns,
    L"실행 파일이 사라진 App Paths 등록을 찾는 중…", L"선택한 App Paths 기본값을 백업하고 정리하는 중…",
    L"정리할 App Paths 등록을 찾지 못했습니다.", L"선택한 등록의 실행 파일 기본값을 제거합니다.", L"백업 파일"};
constexpr CleanupLabels app_paths_history_labels{L"App Paths 정리 기록", app_paths_history_columns,
    L"App Paths 정리 기록을 읽는 중…", L"선택한 App Paths 기본값을 복원하는 중…",
    L"기록된 App Paths 정리가 없습니다.", L"", L""};
constexpr CleanupLabels shell_labels{L"탐색기 셸 확장 진단", shell_columns,
    L"탐색기 우클릭 메뉴의 등록과 DLL 경로를 확인하는 중…", L"",
    L"확인할 우클릭 메뉴 확장 등록을 찾지 못했습니다.", L"", L""};
constexpr CleanupLabels task_cleanup_labels{L"끊어진 예약 작업 진단", task_cleanup_columns,
    L"예약 작업의 실행 파일과 스크립트 경로를 확인하는 중…", L"선택한 예약 작업을 백업하고 비활성화하는 중…",
    L"누락되었거나 경로를 확인하기 어려운 예약 작업을 찾지 못했습니다.",
    L"선택한 작업의 다음 실행을 비활성화합니다. 실행 중인 인스턴스는 계속 실행됩니다.", L""};
constexpr CleanupLabels task_cleanup_history_labels{L"예약 작업 비활성화 기록", task_cleanup_history_columns,
    L"예약 작업 비활성화 기록을 읽는 중…", L"선택한 예약 작업의 사용 상태를 복원하는 중…",
    L"비활성화된 예약 작업 기록이 없습니다.", L"", L""};
constexpr CleanupLabels start_menu_labels{L"시작 메뉴 바로가기 정리", start_menu_columns,
    L"대상이 사라진 시작 메뉴 바로가기를 찾는 중…", L"선택한 바로가기를 백업하고 삭제하는 중…",
    L"정리할 시작 메뉴 바로가기를 찾지 못했습니다.", L"시작 메뉴에서 선택한 바로가기를 삭제합니다.", L"백업 폴더"};
constexpr CleanupLabels storage_labels{L"저장 공간 정리", storage_columns,
    L"임시 파일, 오류 보고서 및 덤프, 휴지통을 확인하는 중…", L"선택한 항목을 삭제하는 중…",
    L"정리할 저장 공간 항목을 찾지 못했습니다.", L"선택한 파일과 휴지통 항목을 영구 삭제합니다.", L""};

View scope_label(ProgramScope scope) { return scope == ProgramScope::user ? L"현재 사용자" : L"컴퓨터"; }

View association_source_label(AssociationSource source) {
    switch (source) {
    case AssociationSource::extension_default: return L"확장자 기본 등록";
    case AssociationSource::direct_extension: return L"확장자 직접 연결";
    case AssociationSource::open_with: return L"연결 프로그램 후보";
    case AssociationSource::user_choice: return L"사용자 선택 등록";
    case AssociationSource::application: return L"앱 열기 등록";
    }
    return {};
}

View association_change_label(RegistryCleanupState state) {
    switch (state) {
    case RegistryCleanupState::pending: return L"삭제 미확인";
    case RegistryCleanupState::removed: return L"복원 가능";
    case RegistryCleanupState::restored: return L"복원 완료";
    case RegistryCleanupState::conflict: return L"변경 충돌";
    }
    return {};
}

View shell_state_label(ShellExtensionState state) {
    switch (state) {
    case ShellExtensionState::missing_dll: return L"DLL 누락";
    case ShellExtensionState::no_native_server: return L"네이티브 서버 없음";
    case ShellExtensionState::unresolved: return L"판정 보류";
    case ShellExtensionState::present: return L"DLL 있음";
    }
    return {};
}

struct CleanupDialog {
    ui::DialogAppearance appearance;
    ui::DetailImages images;
    const CleanupPage page;
    const RegistryCleanupKind registry_kind;
    const CleanupLabels& labels;
    HWND list{};
    RegistryCleanupScan registry;
    RegistryCleanupHistory history;
    ShellExtensionScan shell;
    TaskCleanupScan tasks;
    std::vector<Change> task_history;
    std::vector<Text> task_history_warnings;
    std::vector<size_t> displayed_diagnostics;
    std::vector<Text> action_notes;
    StartMenuScan start_menu;
    StorageScan storage;
    std::optional<CleanupResult> result;
    Text error, summary;
    bool selection_pending = false;
    bool applying = false, closing = false;
    bool show_unresolved = false;
    std::jthread worker;

    explicit CleanupDialog(ui::Theme theme, CleanupPage page,
                           RegistryCleanupKind history_kind = RegistryCleanupKind::file_association)
        : appearance(theme), page(page),
          registry_kind(page == CleanupPage::app_paths ? RegistryCleanupKind::app_paths : history_kind),
          labels(page == CleanupPage::storage ? storage_labels : page == CleanupPage::start_menu ? start_menu_labels :
                 page == CleanupPage::shell_extensions ? shell_labels :
                 page == CleanupPage::tasks ? task_cleanup_labels :
                 page == CleanupPage::task_history ? task_cleanup_history_labels :
                 page == CleanupPage::registry_history ?
                    (registry_kind == RegistryCleanupKind::app_paths ? app_paths_history_labels : association_history_labels) :
                    (registry_kind == RegistryCleanupKind::app_paths ? app_paths_labels : association_labels)) {}

    bool has_history() const {
        return page == CleanupPage::associations || page == CleanupPage::app_paths || page == CleanupPage::tasks;
    }

    bool is_history() const { return page == CleanupPage::registry_history || page == CleanupPage::task_history; }
    bool diagnostic() const { return page == CleanupPage::tasks || page == CleanupPage::shell_extensions; }

    void filter_diagnostics() {
        displayed_diagnostics.clear();
        if (page == CleanupPage::tasks) {
            for (size_t i = 0; i < tasks.entries.size(); ++i)
                if (tasks.entries[i].health == Health::missing || show_unresolved) displayed_diagnostics.push_back(i);
        }
        if (page == CleanupPage::shell_extensions) {
            for (size_t i = 0; i < shell.entries.size(); ++i) {
                const auto state = shell.entries[i].state;
                if (state == ShellExtensionState::missing_dll || state == ShellExtensionState::no_native_server ||
                    (show_unresolved && state == ShellExtensionState::unresolved)) displayed_diagnostics.push_back(i);
            }
        }
    }

    size_t count() const {
        if (!error.empty()) return 0;
        if (page == CleanupPage::storage) return storage.entries.size();
        if (diagnostic()) return displayed_diagnostics.size();
        if (page == CleanupPage::task_history) return task_history.size();
        if (page == CleanupPage::registry_history) return history.entries.size();
        return page == CleanupPage::start_menu ? start_menu.entries.size() : registry.entries.size();
    }
    const std::vector<Text>& warnings() const {
        if (page == CleanupPage::storage) return storage.warnings;
        if (page == CleanupPage::shell_extensions) return shell.warnings;
        if (page == CleanupPage::tasks) return tasks.warnings;
        if (page == CleanupPage::task_history) return task_history_warnings;
        if (page == CleanupPage::registry_history) return history.warnings;
        return page == CleanupPage::start_menu ? start_menu.warnings : registry.warnings;
    }

    bool can_apply() const {
        if (!ListView_GetSelectedCount(list)) return false;
        if (page == CleanupPage::tasks) {
            for (int row = -1; (row = ListView_GetNextItem(list, row, LVNI_SELECTED)) >= 0;)
                if (static_cast<size_t>(row) < count() && !tasks.entries[displayed_diagnostics[row]].snapshot.fields.empty())
                    return true;
            return false;
        }
        const int row = ListView_GetNextItem(list, -1, LVNI_SELECTED);
        if (page == CleanupPage::task_history)
            return row >= 0 && static_cast<size_t>(row) < task_history.size() &&
                !task_history[row].restored && task_history[row].review == Review::matches;
        if (page != CleanupPage::registry_history) return true;
        return row >= 0 && static_cast<size_t>(row) < history.entries.size() &&
            history.entries[row].state == RegistryCleanupState::removed;
    }

    View cell(size_t row, int column, Text& formatted) const {
        if (page == CleanupPage::tasks) {
            const auto& entry = tasks.entries[displayed_diagnostics[row]];
            switch (column) {
            case 0: return entry.name;
            case 1:
                if (entry.health == Health::missing) {
                    if (!entry.enabled) return L"대상 누락 · 이미 비활성";
                    if (entry.snapshot.fields.empty()) return L"대상 누락 · 등록 확인 불가";
                    return entry.evidence == L"missing-script" ? L"로컬 스크립트 누락" : L"로컬 실행 파일 누락";
                }
                if (entry.evidence == L"multiple-or-no-actions") return L"판정 보류 · 동작 수";
                if (entry.evidence == L"non-executable-action") return L"판정 보류 · 특수 동작";
                return L"판정 보류 · 대상 불명확";
            case 2: return entry.target;
            case 3: return entry.trigger;
            case 4: return entry.command;
            default: return entry.path;
            }
        }
        if (page == CleanupPage::task_history) {
            const auto& entry = task_history[row];
            switch (column) {
            case 0:
                if (entry.restored) return L"복원 완료";
                if (entry.review == Review::matches) return L"복원 가능";
                if (entry.review == Review::differs || entry.review == Review::superseded) return L"변경 충돌";
                return L"비활성화 미확인";
            case 1: formatted = format_timestamp(entry.timestamp, true); return formatted;
            case 2: return entry.id.name;
            default: return entry.token;
            }
        }
        if (page == CleanupPage::shell_extensions) {
            const auto& entry = shell.entries[displayed_diagnostics[row]];
            switch (column) {
            case 0: return shell_state_label(entry.state);
            case 1: return entry.handler;
            case 2: return entry.file_class;
            case 3: return entry.dll;
            case 4: return entry.clsid;
            case 5: return entry.registry_path;
            case 6: return entry.server_registry_path;
            default: return entry.server_value;
            }
        }
        if (page == CleanupPage::registry_history) {
            const auto& change = history.entries[row];
            switch (column) {
            case 0: return association_change_label(change.state);
            case 1: formatted = format_timestamp(change.timestamp, true); return formatted;
            case 2: return registry_kind == RegistryCleanupKind::app_paths ? change.entry.registration : change.entry.extensions;
            case 3: return change.entry.command;
            case 4: return change.entry.registry_path;
            default: return change.id;
            }
        }
        if (page == CleanupPage::storage) {
            const auto& entry = storage.entries[row];
            switch (column) {
            case 0: return storage_categories[static_cast<size_t>(entry.kind)];
            case 1: return entry.name;
            case 2:
                formatted = entry.bytes ? display_bytes(entry.bytes) : L"—";
                return formatted;
            case 3:
                formatted = entry.date ? format_timestamp(entry.date, true) : L"—";
                return formatted;
            default: return entry.location;
            }
        }
        if (page == CleanupPage::start_menu) {
            const auto& entry = start_menu.entries[row];
            const View path(entry.path.native());
            if (column == 0) {
                const auto leaf = path.substr(path.find_last_of(L'\\') + 1);
                return leaf.substr(0, leaf.size() - 4);
            }
            if (column == 1) return entry.common ? L"모든 사용자" : L"현재 사용자";
            return column == 2 ? View(entry.target) : path;
        }
        const auto& entry = registry.entries[row];
        if (page == CleanupPage::app_paths) {
            switch (column) {
            case 0: return entry.registration;
            case 1: return L"기본값의 로컬 실행 파일 누락";
            case 2: return entry.executable;
            case 3: return scope_label(entry.scope);
            case 4: return entry.command;
            default: return entry.registry_path;
            }
        }
        switch (column) {
        case 0: return entry.extensions;
        case 1:
            for (const auto& reference : entry.references) {
                if (!formatted.empty()) formatted += L" / ";
                if (!reference.extension.empty()) formatted += reference.extension + L" ";
                formatted += association_source_label(reference.source);
                formatted += L" (";
                formatted += scope_label(reference.scope);
                formatted += L")";
            }
            return formatted;
        case 2: return entry.executable;
        case 3: return entry.registration;
        case 4: return scope_label(entry.scope);
        case 5: return entry.command;
        default: return entry.registry_path;
        }
    }

    void start(HWND hwnd, std::vector<size_t> selection = {}) {
        applying = !selection.empty();
        SetDlgItemTextW(hwnd, cleanup_summary, applying ? labels.applying : labels.scanning);
        EnableWindow(GetDlgItem(hwnd, cleanup_apply), FALSE);
        EnableWindow(GetDlgItem(hwnd, cleanup_history), FALSE);
        EnableWindow(GetDlgItem(hwnd, cleanup_refresh), FALSE);
        EnableWindow(GetDlgItem(hwnd, cleanup_details), FALSE);
        EnableWindow(GetDlgItem(hwnd, cleanup_unresolved), FALSE);
        EnableWindow(GetDlgItem(hwnd, IDCANCEL), !applying);
        error.clear();
        result.reset();
        const bool apply = applying;
        worker = std::jthread([this, hwnd, apply, selection = std::move(selection)](std::stop_token cancellation) {
            try {
                if (page == CleanupPage::shell_extensions) {
                    shell = scan_shell_extensions(cancellation);
                } else if (page == CleanupPage::tasks) {
                    if (apply) {
                        result.emplace();
                        for (const auto row : selection) {
                            try { (void)disable_broken_task(tasks.entries[row]); ++result->changed; }
                            catch (const Failure& failure) { result->errors.push_back(tasks.entries[row].path + L": " + failure.message); }
                        }
                    } else tasks = scan_task_cleanup(cancellation);
                } else if (page == CleanupPage::task_history) {
                    if (apply) {
                        restore_broken_task(task_history[selection.front()].token);
                        result.emplace();
                        result->changed = 1;
                    } else {
                        task_history_warnings.clear();
                        task_history = task_cleanup_history(task_history_warnings);
                    }
                } else if (page == CleanupPage::registry_history) {
                    if (apply) {
                        restore_registry_entry(registry_kind, history.entries[selection.front()].id);
                        result.emplace();
                        result->changed = 1;
                    } else history = registry_cleanup_history(registry_kind, cancellation);
                } else if (page == CleanupPage::storage) {
                    if (apply) {
                        std::vector<StorageItem> entries;
                        for (const auto row : selection) entries.push_back(storage.entries[row]);
                        result = clean_storage(entries);
                    } else storage = scan_storage(cancellation);
                } else if (page == CleanupPage::start_menu) {
                    if (apply) {
                        std::vector<BrokenStartShortcut> entries;
                        for (const auto row : selection) entries.push_back(start_menu.entries[row]);
                        result = clean_start_menu(entries);
                    } else start_menu = scan_start_menu(cancellation);
                } else if (apply) {
                    std::vector<RegistryCleanupEntry> entries;
                    for (const auto row : selection) entries.push_back(registry.entries[row]);
                    result = clean_registry_entries(registry_kind, entries);
                } else registry = page == CleanupPage::app_paths ? scan_broken_app_paths(cancellation) :
                                                                  scan_broken_associations(cancellation);
            } catch (const Failure& failure) {
                if (failure.code != ERROR_CANCELLED) error = failure.message;
            } catch (const std::exception&) {
                error = L"정리 작업을 처리할 수 없습니다.";
            }
            while (!PostMessageW(hwnd, cleanup_ready, 0, 0)) {
                if (GetLastError() != ERROR_NOT_ENOUGH_QUOTA || !IsWindow(hwnd)) break;
                Sleep(1);
            }
        });
    }
};

Text storage_summary(const StorageScan& scan) {
    ULONGLONG totals[std::size(storage_categories)]{};
    bool unknown = false;
    for (const auto& entry : scan.entries) {
        if (entry.bytes) totals[static_cast<size_t>(entry.kind)] += *entry.bytes;
        else unknown = true;
    }
    return L"임시 파일 " + display_bytes(totals[0]) + L"   ·   오류 보고서 및 덤프 " + display_bytes(totals[1]) +
           L"   ·   휴지통 " + display_bytes(totals[2]) + L"   ·   합계 " +
           display_bytes(totals[0] + totals[1] + totals[2]) + (unknown ? L" (확인된 크기)" : L"");
}

void show_storage_selection(HWND hwnd, const CleanupDialog& dialog) {
    ULONGLONG total = 0;
    bool unknown = false;
    for (int row = -1; (row = ListView_GetNextItem(dialog.list, row, LVNI_SELECTED)) >= 0;) {
        const auto bytes = dialog.storage.entries[row].bytes;
        if (bytes) total += *bytes;
        else unknown = true;
    }
    const auto selected = ListView_GetSelectedCount(dialog.list);
    auto summary = dialog.summary;
    if (selected) summary += L"\r\n선택 " + std::to_wstring(selected) + L"개 · " + display_bytes(total) +
                             (unknown ? L" (확인된 크기)" : L"");
    SetDlgItemTextW(hwnd, cleanup_summary, summary.c_str());
}

void arrange_cleanup(HWND hwnd, const CleanupDialog& dialog) {
    RECT area{};
    GetClientRect(hwnd, &area);
    const auto& core = dialog.appearance.core;
    const int pad = core.px(ui::space::sm), row = core.px(ui::metrics::toolbarButton);
    const int right = area.right - pad, footer = area.bottom - pad - row;
    const int option_width = core.px(134);
    ui::place(GetDlgItem(hwnd, cleanup_summary), {pad, pad, right - (dialog.diagnostic() ? option_width + pad : 0), pad + 2 * row});
    ui::place(GetDlgItem(hwnd, cleanup_unresolved), {right - option_width, pad, right, pad + row});
    ui::place(dialog.list, {pad, 2 * pad + 2 * row, right, footer - pad});
    ui::place(GetDlgItem(hwnd, cleanup_apply), {pad, footer, pad + core.px(104), footer + row});
    int left = pad + core.px(111);
    if (dialog.has_history()) {
        ui::place(GetDlgItem(hwnd, cleanup_history), {left, footer, left + core.px(86), footer + row});
        left += core.px(93);
    }
    ui::place(GetDlgItem(hwnd, cleanup_refresh), {left, footer, left + core.px(74), footer + row});
    left += core.px(81);
    ui::place(GetDlgItem(hwnd, cleanup_details), {left, footer, left + core.px(74), footer + row});
    ui::place(GetDlgItem(hwnd, IDCANCEL), {right - core.px(76), footer, right, footer + row});
}

Text joined_notes(std::span<const Text> notes) {
    Text result;
    for (const auto& note : notes) {
        if (!result.empty()) result += L"\r\n\r\n";
        result += note;
    }
    return result;
}

void show_cleanup_result(HWND hwnd, const CleanupResult& result, const CleanupDialog& dialog) {
    const auto& labels = dialog.labels;
    const bool restoring = dialog.is_history();
    Text message = (restoring ? L"복원한 항목 " : L"정리한 항목 ") + std::to_wstring(result.changed) + L"개";
    if (!result.backup.empty()) message += Text(L"\r\n\r\n") + labels.backup + L"\r\n" + result.backup.wstring();
    if (!result.errors.empty()) {
        message += L"\r\n\r\n처리하지 못한 항목 " + std::to_wstring(result.errors.size()) + L"개\r\n\r\n" + joined_notes(result.errors);
        show_text_details(hwnd, dialog.appearance.core.theme(), labels.title, std::move(message));
    } else MessageBoxW(hwnd, message.c_str(), labels.title, MB_OK | MB_ICONINFORMATION);
}

void show_cleanup_scan(HWND hwnd, CleanupDialog& dialog) {
    Text summary;
    if (!dialog.error.empty()) summary = dialog.error;
    else if (dialog.page == CleanupPage::tasks) {
        const auto actionable = std::ranges::count_if(dialog.tasks.entries, [](const auto& item) {
            return !item.snapshot.fields.empty();
        });
        const auto unresolved = std::ranges::count(dialog.tasks.entries, Health::unknown, &TaskCleanupEntry::health);
        summary = L"비활성화 가능 " + std::to_wstring(actionable) +
                  L"개 · 판정 보류 " + std::to_wstring(unresolved) + L"개";
    } else if (dialog.page == CleanupPage::shell_extensions) {
        const auto count = [&](ShellExtensionState state) {
            return std::ranges::count(dialog.shell.entries, state, &ShellExtension::state);
        };
        summary = L"DLL 누락 " + std::to_wstring(count(ShellExtensionState::missing_dll)) +
            L"개 · 네이티브 서버 없음 " + std::to_wstring(count(ShellExtensionState::no_native_server)) +
            L"개 · 판정 보류 " + std::to_wstring(count(ShellExtensionState::unresolved)) + L"개";
    } else if (!dialog.count()) summary = dialog.labels.empty;
    else if (dialog.is_history())
        summary = L"복원 가능한 항목을 선택하세요. 정리 이후 변경된 등록은 변경 충돌로 표시됩니다.";
    else if (dialog.page == CleanupPage::storage) summary = storage_summary(dialog.storage);
    else summary = L"정리 후보 " + std::to_wstring(dialog.count()) + L"개 · Ctrl 또는 Shift로 항목을 선택하세요.";
    if (!dialog.warnings().empty())
        summary += L"\r\n확인하지 못한 항목 " + std::to_wstring(dialog.warnings().size()) + L"건";
    dialog.summary = std::move(summary);
    SetDlgItemTextW(hwnd, cleanup_summary, dialog.summary.c_str());
    ListView_SetItemCountEx(dialog.list, static_cast<int>(dialog.count()), 0);
    EnableWindow(GetDlgItem(hwnd, cleanup_apply), dialog.can_apply());
    EnableWindow(GetDlgItem(hwnd, cleanup_history), dialog.has_history());
    EnableWindow(GetDlgItem(hwnd, cleanup_refresh), TRUE);
    EnableWindow(GetDlgItem(hwnd, cleanup_details), !dialog.action_notes.empty() || !dialog.warnings().empty() || !dialog.error.empty());
    EnableWindow(GetDlgItem(hwnd, cleanup_unresolved), dialog.diagnostic());
}

INT_PTR CALLBACK cleanup_proc(HWND hwnd, UINT message, WPARAM wp, LPARAM lp) {
    auto* dialog = reinterpret_cast<CleanupDialog*>(GetWindowLongPtrW(hwnd, DWLP_USER));
    if (message == WM_INITDIALOG) {
        dialog = reinterpret_cast<CleanupDialog*>(lp);
        SetWindowLongPtrW(hwnd, DWLP_USER, lp);
        dialog->list = GetDlgItem(hwnd, cleanup_list);
        SetWindowTextW(hwnd, dialog->labels.title);
        if (dialog->is_history() || dialog->page == CleanupPage::shell_extensions) {
            SetWindowLongPtrW(dialog->list, GWL_STYLE, GetWindowLongPtrW(dialog->list, GWL_STYLE) | LVS_SINGLESEL);
            SetDlgItemTextW(hwnd, cleanup_apply,
                dialog->page == CleanupPage::shell_extensions ? L"등록 경로 복사" : L"선택 복원…");
        }
        if (dialog->page == CleanupPage::tasks) SetDlgItemTextW(hwnd, cleanup_apply, L"선택 비활성화…");
        ShowWindow(GetDlgItem(hwnd, cleanup_history), dialog->has_history() ? SW_SHOWNA : SW_HIDE);
        ShowWindow(GetDlgItem(hwnd, cleanup_unresolved), dialog->diagnostic() ? SW_SHOWNA : SW_HIDE);
        dialog->appearance.apply(hwnd, GetDpiForWindow(hwnd));
        const auto& core = dialog->appearance.core;
        (void)ui::style_list(core, dialog->list);
        (void)dialog->images.reset(dialog->list, core.dpi());
        (void)ui::style_button(GetDlgItem(hwnd, cleanup_apply), ui::Button::secondary);
        (void)ui::style_button(GetDlgItem(hwnd, cleanup_history), ui::Button::secondary);
        (void)ui::style_button(GetDlgItem(hwnd, cleanup_refresh), ui::Button::secondary);
        (void)ui::style_button(GetDlgItem(hwnd, cleanup_details), ui::Button::secondary);
        (void)ui::style_button(GetDlgItem(hwnd, IDCANCEL), ui::Button::primary);
        ListView_SetExtendedListViewStyle(dialog->list, LVS_EX_DOUBLEBUFFER | LVS_EX_FULLROWSELECT | LVS_EX_LABELTIP);
        const auto columns = dialog->labels.columns;
        for (int i = 0; i < static_cast<int>(columns.size()); ++i) {
            LVCOLUMNW column{};
            column.mask = LVCF_TEXT | LVCF_WIDTH;
            column.pszText = const_cast<LPWSTR>(columns[i].label);
            column.cx = core.px(columns[i].width);
            ListView_InsertColumn(dialog->list, i, &column);
        }
        arrange_cleanup(hwnd, *dialog);
        dialog->start(hwnd);
        return TRUE;
    }
    if (!dialog) return FALSE;
    switch (message) {
    case WM_SIZE:
        arrange_cleanup(hwnd, *dialog);
        return TRUE;
    case WM_DPICHANGED: {
        dialog->appearance.apply(hwnd, HIWORD(wp));
        const auto& core = dialog->appearance.core;
        (void)ui::style_list(core, dialog->list);
        (void)dialog->images.reset(dialog->list, core.dpi());
        const auto columns = dialog->labels.columns;
        for (int i = 0; i < static_cast<int>(columns.size()); ++i)
            ListView_SetColumnWidth(dialog->list, i, core.px(columns[i].width));
        const auto& rect = *reinterpret_cast<const RECT*>(lp);
        SetWindowPos(hwnd, nullptr, rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top,
                     SWP_NOACTIVATE | SWP_NOZORDER);
        arrange_cleanup(hwnd, *dialog);
        return TRUE;
    }
    case WM_GETMINMAXINFO:
        reinterpret_cast<MINMAXINFO*>(lp)->ptMinTrackSize =
            {dialog->appearance.core.px(460), dialog->appearance.core.px(300)};
        return TRUE;
    case cleanup_ready: {
        dialog->worker.join();
        if (dialog->closing) {
            EndDialog(hwnd, 0);
            return TRUE;
        }
        if (dialog->applying) {
            if (dialog->result) {
                dialog->action_notes = dialog->result->errors;
                show_cleanup_result(hwnd, *dialog->result, *dialog);
            } else {
                dialog->action_notes = {dialog->error};
                show_text_details(hwnd, dialog->appearance.core.theme(), dialog->labels.title, dialog->error);
            }
            ListView_SetItemCountEx(dialog->list, 0, 0);
            dialog->start(hwnd);
            return TRUE;
        }
        dialog->filter_diagnostics();
        show_cleanup_scan(hwnd, *dialog);
        return TRUE;
    }
    case cleanup_selection_changed:
        dialog->selection_pending = false;
        if (!dialog->worker.joinable() && dialog->page == CleanupPage::storage)
            show_storage_selection(hwnd, *dialog);
        return TRUE;
    case WM_NOTIFY: {
        const auto* header = reinterpret_cast<const NMHDR*>(lp);
        if (header->hwndFrom != dialog->list || dialog->worker.joinable()) break;
        if (header->code == LVN_GETDISPINFOW) {
            auto& item = reinterpret_cast<NMLVDISPINFOW*>(lp)->item;
            if ((item.mask & LVIF_TEXT) && item.pszText && item.cchTextMax > 0 && item.iItem >= 0 &&
                static_cast<size_t>(item.iItem) < dialog->count()) {
                Text formatted;
                const auto text = dialog->cell(static_cast<size_t>(item.iItem), item.iSubItem, formatted);
                const auto copied = std::min(text.size(), static_cast<size_t>(item.cchTextMax - 1));
                std::copy_n(text.data(), copied, item.pszText);
                item.pszText[copied] = L'\0';
            }
            return TRUE;
        }
        if (header->code == LVN_ITEMCHANGED || header->code == LVN_ODSTATECHANGED) {
            EnableWindow(GetDlgItem(hwnd, cleanup_apply), dialog->can_apply());
            if (dialog->page == CleanupPage::storage && !dialog->selection_pending)
                dialog->selection_pending = PostMessageW(hwnd, cleanup_selection_changed, 0, 0) != FALSE;
        }
        break;
    }
    case WM_CLOSE:
        SendMessageW(hwnd, WM_COMMAND, IDCANCEL, 0);
        return TRUE;
    case WM_COMMAND:
        if (LOWORD(wp) == IDCANCEL) {
            if (!dialog->worker.joinable()) EndDialog(hwnd, 0);
            else if (!dialog->applying) {
                dialog->closing = true;
                dialog->worker.request_stop();
            }
            return TRUE;
        }
        if (!dialog->worker.joinable()) {
            switch (LOWORD(wp)) {
            case cleanup_refresh:
                ListView_SetItemCountEx(dialog->list, 0, 0);
                dialog->start(hwnd);
                return TRUE;
            case cleanup_details: {
                auto notes = joined_notes(dialog->warnings());
                if (!dialog->error.empty()) notes = dialog->error + L"\r\n\r\n" + notes;
                if (!dialog->action_notes.empty()) {
                    if (!notes.empty()) notes += L"\r\n\r\n";
                    notes += L"최근 작업\r\n\r\n" + joined_notes(dialog->action_notes);
                }
                if (!notes.empty()) show_text_details(hwnd, dialog->appearance.core.theme(), L"정리 상세 정보", std::move(notes));
                return TRUE;
            }
            case cleanup_unresolved:
                dialog->show_unresolved = IsDlgButtonChecked(hwnd, cleanup_unresolved) == BST_CHECKED;
                ListView_SetItemCountEx(dialog->list, 0, 0);
                dialog->filter_diagnostics();
                show_cleanup_scan(hwnd, *dialog);
                return TRUE;
            }
        }
        if (LOWORD(wp) == cleanup_history && dialog->has_history() && !dialog->worker.joinable()) {
            CleanupDialog history(dialog->appearance.core.theme(), dialog->page == CleanupPage::tasks ?
                CleanupPage::task_history : CleanupPage::registry_history, dialog->registry_kind);
            DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(cleanup_dialog), hwnd, cleanup_proc,
                            reinterpret_cast<LPARAM>(&history));
            ListView_SetItemCountEx(dialog->list, 0, 0);
            dialog->start(hwnd);
            return TRUE;
        }
        if (LOWORD(wp) == cleanup_apply && !dialog->worker.joinable() && !dialog->applying && dialog->can_apply()) {
            if (dialog->page == CleanupPage::shell_extensions) {
                const int selected = ListView_GetNextItem(dialog->list, -1, LVNI_SELECTED);
                if (selected >= 0 && static_cast<size_t>(selected) < dialog->count())
                    copy_path(hwnd, dialog->shell.entries[dialog->displayed_diagnostics[selected]].registry_path);
                return TRUE;
            }
            std::vector<size_t> selection;
            size_t skipped = 0;
            for (int row = -1; (row = ListView_GetNextItem(dialog->list, row, LVNI_SELECTED)) >= 0;) {
                if (static_cast<size_t>(row) >= dialog->count()) continue;
                if (dialog->page == CleanupPage::tasks) {
                    const auto index = dialog->displayed_diagnostics[row];
                    if (dialog->tasks.entries[index].snapshot.fields.empty()) ++skipped;
                    else selection.push_back(index);
                } else selection.push_back(static_cast<size_t>(row));
            }
            if (selection.empty()) return TRUE;
            Text prompt;
            if (dialog->page == CleanupPage::task_history) {
                selection.resize(1);
                prompt = L"선택한 예약 작업을 다시 사용하도록 설정하시겠습니까?";
            } else if (dialog->page == CleanupPage::registry_history) {
                selection.resize(1);
                prompt = dialog->registry_kind == RegistryCleanupKind::app_paths ?
                    L"선택한 등록의 원래 실행 파일 기본값을 복원하시겠습니까?" :
                    L"선택한 항목의 원래 열기 명령을 복원하시겠습니까?";
            } else {
                prompt = L"선택한 항목 " + std::to_wstring(selection.size()) +
                    (dialog->page == CleanupPage::tasks ? L"개를 비활성화하시겠습니까?\r\n\r\n" : L"개를 정리하시겠습니까?\r\n\r\n");
                if (dialog->page != CleanupPage::storage) prompt += L"먼저 백업을 저장합니다. ";
                prompt += dialog->labels.confirm;
                if (skipped) prompt += L"\r\n비활성화 조건을 충족하지 않는 항목 " + std::to_wstring(skipped) + L"개는 제외합니다.";
            }
            if (MessageBoxW(hwnd, prompt.c_str(), dialog->labels.title, MB_YESNO | MB_DEFBUTTON2 | MB_ICONWARNING) == IDYES)
                dialog->start(hwnd, std::move(selection));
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

void show_association_cleanup(HWND owner, ui::Theme theme) {
    CleanupDialog context(theme, CleanupPage::associations);
    DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(cleanup_dialog), owner, cleanup_proc,
                    reinterpret_cast<LPARAM>(&context));
}

void show_app_paths_cleanup(HWND owner, ui::Theme theme) {
    CleanupDialog context(theme, CleanupPage::app_paths);
    DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(cleanup_dialog), owner, cleanup_proc,
                    reinterpret_cast<LPARAM>(&context));
}

void show_shell_extension_diagnostics(HWND owner, ui::Theme theme) {
    CleanupDialog context(theme, CleanupPage::shell_extensions);
    DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(cleanup_dialog), owner, cleanup_proc,
                    reinterpret_cast<LPARAM>(&context));
}

void show_task_cleanup(HWND owner, ui::Theme theme) {
    CleanupDialog context(theme, CleanupPage::tasks);
    DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(cleanup_dialog), owner, cleanup_proc,
                    reinterpret_cast<LPARAM>(&context));
}

void show_file_audit(HWND owner, ui::Theme theme, Text path) {
    show_text_details(owner, theme, L"파일 서명 검사", L"디지털 서명과 SHA-256을 확인하는 중…",
        [path = std::move(path)](std::stop_token cancellation) {
            return file_audit_text(audit_file(path, true, cancellation));
        });
}

void reveal_startup_target(HWND owner, const Text& path) {
    try {
        if (local_file_health(fs::path(path)) != Health::present)
            fail(L"탐색기에서 선택할 수 있는 로컬 파일 경로를 확인하지 못했습니다.", ERROR_NOT_SUPPORTED);
        Com com;
        PIDLIST_ABSOLUTE item{};
        check_hresult(SHParseDisplayName(path.c_str(), nullptr, &item, 0, nullptr), L"Find target in Explorer");
        const std::unique_ptr<void, decltype(&CoTaskMemFree)> guard(reinterpret_cast<void*>(item), CoTaskMemFree);
        check_hresult(SHOpenFolderAndSelectItems(item, 0, nullptr, 0), L"Show target in Explorer");
    } catch (const Failure& error) {
        MessageBoxW(owner, error.message.c_str(), L"대상 파일 위치", MB_OK | MB_ICONERROR);
    }
}

void show_startup_registration(HWND owner, ui::Theme theme, const Id& id) {
    try {
        auto report = startup_registration_location(id);
        if (id.source <= Source::once_machine32) report += L"\r\n값 이름   " + id.name;
        show_text_details(owner, theme, L"시작 항목 등록 위치", std::move(report));
    } catch (const Failure& error) {
        MessageBoxW(owner, error.message.c_str(), L"시작 항목 등록 위치", MB_OK | MB_ICONERROR);
    }
}

void show_startup_file_audit(HWND owner, ui::Theme theme, std::vector<Entry> entries) {
    show_text_details(owner, theme, L"목록의 파일 서명 검사", L"목록에 표시된 시작 파일의 서명을 확인하는 중…",
        [entries = std::move(entries)](std::stop_token cancellation) {
            const auto reports = audit_startup_files(entries, cancellation);
            if (reports.empty()) return Text(L"현재 목록에 검사할 실행 파일이 없습니다.");
            const auto trusted = std::ranges::count_if(reports, [](const auto& item) {
                return item.file.status == SignatureStatus::trusted;
            });
            Text report = L"고유 파일 " + std::to_wstring(reports.size()) + L"개 · 로컬 신뢰 정책 통과 " +
                std::to_wstring(trusted) + L"개\r\n인증서 해지 상태는 조회하지 않았습니다.";
            for (const auto state : {SignatureStatus::invalid, SignatureStatus::untrusted, SignatureStatus::unsigned_file,
                                     SignatureStatus::unavailable, SignatureStatus::trusted}) {
                for (const auto& item : reports) {
                    if (item.file.status != state) continue;
                    report += L"\r\n\r\n" + Text(signature_label(state)) + L"   " + item.file.path;
                    if (!item.file.signer.empty()) report += L"\r\n서명자   " + item.file.signer;
                    if (!item.error.empty()) report += L"\r\n" + item.error;
                    for (const auto& registration : item.registrations) report += L"\r\n" + registration;
                }
            }
            return report;
        });
}

void show_startup_audit(HWND owner, ui::Theme theme, bool capture) {
    show_text_details(owner, theme, L"시작 항목 변경 비교",
        capture ? L"시작 항목을 조회하고 기준을 저장하는 중…" : L"시작 항목을 다시 조회해 기준과 비교하는 중…",
        [capture](std::stop_token cancellation) {
            const auto file = default_startup_baseline();
            if (capture) {
                const auto current = capture_startup(cancellation);
                save_default_startup_baseline(current);
                Text report = L"기준 저장 완료\r\n\r\n시작 항목 " + std::to_wstring(current.entries.size()) +
                    L"개\r\n저장 시각   " + format_timestamp(current.captured, true) + L"\r\n파일   " + file.native();
                if (!current.warnings.empty()) report += L"\r\n\r\n기준 수집 경고\r\n" + joined_notes(current.warnings);
                return report;
            }
            if (GetFileAttributesW(file.c_str()) == INVALID_FILE_ATTRIBUTES && absent(GetLastError()))
                return Text(L"저장된 기준이 없습니다. 시작 항목 화면에서 기준 저장을 먼저 선택하세요.");
            const auto baseline = load_startup_baseline(file);
            const auto current = capture_startup(cancellation);
            const auto changes = compare_startup(baseline, current);
            Text report = L"기준   " + format_timestamp(baseline.captured, true) +
                L"\r\n현재   " + format_timestamp(current.captured, true) +
                L"\r\n발견된 변경   " + std::to_wstring(changes.size()) + L"개";
            for (const auto& change : changes) {
                if (cancellation.stop_requested()) fail(L"Startup comparison cancelled.", ERROR_CANCELLED);
                const auto& entry = change.after ? *change.after : *change.before;
                const View label = change.kind == StartupDifferenceKind::added ? L"추가" :
                    change.kind == StartupDifferenceKind::removed ? L"사라짐" : L"변경";
                report += L"\r\n\r\n" + Text(label) + L"   " + entry.title + L"\r\n" + id_text(entry.id);
                if (!change.before || !change.after) {
                    if (!entry.command.empty()) report += L"\r\n명령   " + entry.command;
                    continue;
                }
                const auto& before = *change.before;
                const auto& after = *change.after;
                const auto append = [&](View field, View old_value, View new_value) {
                    if (old_value != new_value) report += L"\r\n" + Text(field) + L"   " +
                        Text(old_value) + L" → " + Text(new_value);
                };
                append(L"이름", before.title, after.title);
                append(L"명령", before.command, after.command);
                append(L"실행 조건", before.trigger, after.trigger);
                append(L"사용 상태", before.state, after.state);
                append(L"대상 경로", before.target.path, after.target.path);
                append(L"대상 확인 상태", health_name(before.target.health), health_name(after.target.health));
            }
            if (!baseline.warnings.empty()) report += L"\r\n\r\n기준 수집 경고\r\n" + joined_notes(baseline.warnings);
            if (!current.warnings.empty()) report += L"\r\n\r\n현재 수집 경고\r\n" + joined_notes(current.warnings);
            return report;
        });
}

void show_service_links(HWND owner, ui::Theme theme, Id service) {
    show_text_details(owner, theme, L"서비스 종속 관계", L"서비스 제어 관리자에서 종속 관계를 조회하는 중…",
        [service = std::move(service)](std::stop_token) {
            const auto links = inspect_service_links(service);
            Text report = L"서비스   " + service.name;
            for (const auto kind : {ServiceLinkKind::required_service, ServiceLinkKind::required_group,
                                    ServiceLinkKind::dependent_service}) {
                const View title = kind == ServiceLinkKind::required_service ? L"먼저 필요한 서비스" :
                    kind == ServiceLinkKind::required_group ? L"먼저 필요한 서비스 그룹" : L"이 서비스에 의존하는 서비스";
                report += L"\r\n\r\n" + Text(title);
                bool found = false;
                for (const auto& link : links.entries) {
                    if (link.kind != kind) continue;
                    found = true;
                    report += L"\r\n" + link.name;
                    if (!link.display_name.empty() && !equal(link.display_name, link.name))
                        report += L" · " + link.display_name;
                    if (!link.state.empty()) {
                        const View state = link.state == L"running" ? L"실행 중" : link.state == L"stopped" ? L"중지됨" :
                            link.state == L"unregistered" ? L"등록 없음" : link.state == L"unknown" ? L"확인 불가" : View(link.state);
                        report += L" [" + Text(state) + L"]";
                    }
                }
                if (!found) report += links.warnings.empty() ? L"\r\n없음" : L"\r\n확인된 항목 없음";
            }
            if (!links.warnings.empty()) report += L"\r\n\r\n조회 참고\r\n" + joined_notes(links.warnings);
            return report;
        });
}

void show_start_menu_cleanup(HWND owner, ui::Theme theme) {
    CleanupDialog context(theme, CleanupPage::start_menu);
    DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(cleanup_dialog), owner, cleanup_proc,
                    reinterpret_cast<LPARAM>(&context));
}

#include "residue_ui.inc"

void show_storage_cleanup(HWND owner, ui::Theme theme) {
    CleanupDialog context(theme, CleanupPage::storage);
    DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(cleanup_dialog), owner, cleanup_proc,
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

